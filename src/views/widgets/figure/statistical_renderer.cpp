#include <numkit/ide/views/widgets/figure/statistical_renderer.hpp>

#include <keel/math.h>
#include <numkit/ide/views/widgets/figure/marker_painter.hpp>
#include <numkit/ide/views/widgets/figure/tick_engine.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] guikit::Color resolveBarFill(const WireSeriesData& s, keel::u8 default_alpha = 235u) noexcept {
    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    if (s.face_mode == WireColorMode::None || alpha == 0u) {
        return guikit::Color(0u, 0u, 0u, 0u);
    }
    const WireRgb rgb = (s.face_mode == WireColorMode::Fixed) ? s.face_color : s.color;
    return toGuiColor(rgb, (s.face_alpha < 0.999f) ? alpha : default_alpha);
}

[[nodiscard]] guikit::Color resolveBarStroke(const WireSeriesData& s, guikit::Color fig_bg) noexcept {
    if (s.edge_mode == WireColorMode::None || s.line_style == WireLineStyle::None) {
        return guikit::Color(0u, 0u, 0u, 0u);
    }
    if (s.edge_mode == WireColorMode::Fixed) {
        return toGuiColor(s.edge_color, 235u);
    }
    return resolveFigureInk(fig_bg).WithAlpha(225u);
}

[[nodiscard]] keel::f64 computeMinAdjacentSpacing(keel::ArrayRef<keel::f64> xs) noexcept {
    if (xs.size() < 2u) return 1.0;
    keel::f64 min_dx = keel::Limits<keel::f64>::infinity();
    for (keel::usize i = 1u; i < xs.size(); ++i) {
        const keel::f64 d = keel::abs(xs[i] - xs[i - 1u]);
        if (keel::is_finite(d) && d > 1e-12) {
            min_dx = keel::min(min_dx, d);
        }
    }
    return keel::is_finite(min_dx) ? min_dx : 1.0;
}

} // namespace

void StatisticalRenderer::drawStatisticalSeries(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    guikit::Color fig_bg
) {
    const guikit::Rect pr = box.plot_rect;
    if (pr.w <= 2.0f || pr.h <= 2.0f) return;
    const guikit::Color baseline_col = resolveFigureInk(fig_bg).WithAlpha(180u);

    canvas.PushClip(pr);

    // Count unstacked vertical & horizontal Bar peers so grouped `bar(Y)` auto-clusters cleanly
    keel::usize grouped_v_count = 0u;
    keel::usize grouped_h_count = 0u;
    for (keel::usize i = 0u; i < ax.series.size(); ++i) {
        const WireSeriesData& s = ax.series[i];
        if (!s.visible || s.kind != WireChartKind::Bar || s.bar_stacked) continue;
        if (s.bar_horizontal) ++grouped_h_count;
        else ++grouped_v_count;
    }

    keel::usize grouped_v_idx = 0u;
    keel::usize grouped_h_idx = 0u;
    bool drew_v_baseline = false;
    bool drew_h_baseline = false;
    keel::Array<keel::f64> stacked_pos_accum;
    keel::Array<keel::f64> stacked_neg_accum;

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const WireSeriesData& s = ax.series[si];
        if (!s.visible) continue;

        const bool ry = s.right_y_axis && ax.yy_enabled;
        const keel::f64 y_lo = ry ? state.y2_lo : state.y_lo;
        const keel::f64 y_hi = ry ? state.y2_hi : state.y_hi;
        const bool y_log = ry ? ax.y2_log : ax.y_log;

        switch (s.kind) {
        case WireChartKind::Bar: {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) break;

            const guikit::Color fill_col = resolveBarFill(s, 240u);
            const guikit::Color stroke_col = resolveBarStroke(s, fig_bg);
            const keel::f32 sw = (stroke_col.a > 0u) ? keel::max(0.75f, s.line_width) : 0.0f;

            const keel::f64 min_step = computeMinAdjacentSpacing(s.x.as_ref());
            const keel::f64 bw_frac = keel::clamp(s.bar_width, 0.05, 1.0);

            if (!s.bar_horizontal) {
                keel::usize peer_cnt = 1u;
                keel::usize peer_idx = 0u;
                if (!s.bar_stacked) {
                    peer_cnt = keel::max<keel::usize>(1u, grouped_v_count);
                    peer_idx = grouped_v_idx++;
                }

                const keel::f64 group_span = min_step * (peer_cnt > 1u ? 0.82 : bw_frac);
                const keel::f64 slot_step = group_span / keel::as<keel::f64>(peer_cnt);
                const keel::f64 bar_w_data = (peer_cnt > 1u) ? (slot_step * bw_frac) : group_span;

                if (s.bar_stacked && stacked_pos_accum.size() < n) {
                    stacked_pos_accum.resize(n, s.base_value);
                    stacked_neg_accum.resize(n, s.base_value);
                }

                for (keel::usize k = 0u; k < n; ++k) {
                    const keel::f64 xv = s.x[k];
                    const keel::f64 yv = s.y[k];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;

                    keel::f64 cx_data = xv;
                    if (k < s.aux2.size() && keel::is_finite(s.aux2[k])) {
                        cx_data += s.aux2[k];
                    } else if (peer_cnt > 1u) {
                        cx_data += (keel::as<keel::f64>(peer_idx) - 0.5 * keel::as<keel::f64>(peer_cnt - 1u)) * slot_step;
                    }

                    keel::f64 y0_data = s.base_value;
                    keel::f64 y1_data = yv;
                    if (s.bar_stacked) {
                        if (k < s.aux1.size() && keel::is_finite(s.aux1[k])) {
                            y0_data = s.aux1[k];
                            y1_data = y0_data + yv;
                        } else if (yv >= 0.0) {
                            y0_data = stacked_pos_accum[k];
                            y1_data = y0_data + yv;
                            stacked_pos_accum[k] = y1_data;
                        } else {
                            y0_data = stacked_neg_accum[k];
                            y1_data = y0_data + yv;
                            stacked_neg_accum[k] = y1_data;
                        }
                    }

                    if (y_log && y0_data <= 0.0) {
                        y0_data = keel::max(1e-12, y_lo);
                    }
                    const keel::f32 sx0 = TickEngine::dataToScreenX(cx_data - 0.5 * bar_w_data, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                    const keel::f32 sx1 = TickEngine::dataToScreenX(cx_data + 0.5 * bar_w_data, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                    const keel::f32 sy0 = TickEngine::dataToScreenY(y0_data, y_lo, y_hi, y_log, ax.y_reverse, pr);
                    const keel::f32 sy1 = TickEngine::dataToScreenY(y1_data, y_lo, y_hi, y_log, ax.y_reverse, pr);
                    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) {
                        continue;
                    }
                    const keel::f32 rx = keel::min(sx0, sx1);
                    const keel::f32 ry_px = keel::min(sy0, sy1);
                    const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                    const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));
                    canvas.DrawRoundRect(guikit::Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
                }

                if (!drew_v_baseline && !y_log) {
                    const keel::f32 by = TickEngine::dataToScreenY(s.base_value, y_lo, y_hi, false, ax.y_reverse, pr);
                    if (keel::is_finite(by) && by >= pr.y && by <= pr.Bottom()) {
                        canvas.DrawLine({pr.x, by}, {pr.Right(), by}, baseline_col, 1.0f);
                        drew_v_baseline = true;
                    }
                }
            } else {
                // Horizontal bar (`barh`)
                keel::usize peer_cnt = 1u;
                keel::usize peer_idx = 0u;
                if (!s.bar_stacked) {
                    peer_cnt = keel::max<keel::usize>(1u, grouped_h_count);
                    peer_idx = grouped_h_idx++;
                }

                const keel::f64 group_span = min_step * (peer_cnt > 1u ? 0.82 : bw_frac);
                const keel::f64 slot_step = group_span / keel::as<keel::f64>(peer_cnt);
                const keel::f64 bar_h_data = (peer_cnt > 1u) ? (slot_step * bw_frac) : group_span;

                if (s.bar_stacked && stacked_pos_accum.size() < n) {
                    stacked_pos_accum.resize(n, s.base_value);
                    stacked_neg_accum.resize(n, s.base_value);
                }

                for (keel::usize k = 0u; k < n; ++k) {
                    const keel::f64 y_cat = s.x[k];
                    const keel::f64 x_len = s.y[k];
                    if (!keel::is_finite(y_cat) || !keel::is_finite(x_len)) continue;

                    keel::f64 cy_data = y_cat;
                    if (peer_cnt > 1u) {
                        cy_data += (keel::as<keel::f64>(peer_idx) - 0.5 * keel::as<keel::f64>(peer_cnt - 1u)) * slot_step;
                    }

                    keel::f64 x0_data = s.base_value;
                    keel::f64 x1_data = x_len;
                    if (s.bar_stacked) {
                        if (k < s.aux1.size() && keel::is_finite(s.aux1[k])) {
                            x0_data = s.aux1[k];
                            x1_data = x0_data + x_len;
                        } else if (x_len >= 0.0) {
                            x0_data = stacked_pos_accum[k];
                            x1_data = x0_data + x_len;
                            stacked_pos_accum[k] = x1_data;
                        } else {
                            x0_data = stacked_neg_accum[k];
                            x1_data = x0_data + x_len;
                            stacked_neg_accum[k] = x1_data;
                        }
                    }

                    if (ax.x_log && x0_data <= 0.0) {
                        x0_data = keel::max(1e-12, state.x_lo);
                    }
                    const keel::f32 sx0 = TickEngine::dataToScreenX(x0_data, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                    const keel::f32 sx1 = TickEngine::dataToScreenX(x1_data, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                    const keel::f32 sy0 = TickEngine::dataToScreenY(cy_data - 0.5 * bar_h_data, y_lo, y_hi, y_log, ax.y_reverse, pr);
                    const keel::f32 sy1 = TickEngine::dataToScreenY(cy_data + 0.5 * bar_h_data, y_lo, y_hi, y_log, ax.y_reverse, pr);
                    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) {
                        continue;
                    }
                    const keel::f32 rx = keel::min(sx0, sx1);
                    const keel::f32 ry_px = keel::min(sy0, sy1);
                    const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                    const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));
                    canvas.DrawRoundRect(guikit::Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
                }

                if (!drew_h_baseline && !ax.x_log) {
                    const keel::f32 bx = TickEngine::dataToScreenX(s.base_value, state.x_lo, state.x_hi, false, ax.x_reverse, pr);
                    if (keel::is_finite(bx) && bx >= pr.x && bx <= pr.Right()) {
                        canvas.DrawLine({bx, pr.y}, {bx, pr.Bottom()}, baseline_col, 1.0f);
                        drew_h_baseline = true;
                    }
                }
            }
            break;
        }

        case WireChartKind::Histogram: {
            const keel::usize nbins = s.y.size();
            if (nbins == 0u || s.aux1.size() < nbins + 1u) break;

            const keel::u8 def_alpha = (s.face_alpha < 0.999f)
                ? keel::as<keel::u8>(keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(0), keel::i64(255)))
                : 165u;
            const guikit::Color fill_col = (s.face_mode == WireColorMode::None)
                ? guikit::Color(0u, 0u, 0u, 0u)
                : toGuiColor((s.face_mode == WireColorMode::Fixed) ? s.face_color : s.color, def_alpha);
            const guikit::Color stroke_col = resolveBarStroke(s, fig_bg);
            const keel::f32 sw = (stroke_col.a > 0u) ? keel::max(0.75f, s.line_width) : 0.0f;

            const keel::f64 base_y = y_log ? keel::max(1e-12, y_lo) : 0.0;
            const keel::f32 sy_base = TickEngine::dataToScreenY(base_y, y_lo, y_hi, y_log, ax.y_reverse, pr);

            for (keel::usize b = 0u; b < nbins; ++b) {
                const keel::f64 e0 = s.aux1[b];
                const keel::f64 e1 = s.aux1[b + 1u];
                const keel::f64 cnt = s.y[b];
                if (!keel::is_finite(e0) || !keel::is_finite(e1) || !keel::is_finite(cnt)) continue;
                if (y_log && cnt <= 0.0) continue;

                const keel::f32 sx0 = TickEngine::dataToScreenX(e0, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sx1 = TickEngine::dataToScreenX(e1, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sy1 = TickEngine::dataToScreenY(cnt, y_lo, y_hi, y_log, ax.y_reverse, pr);
                if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy1)) continue;

                const keel::f32 rx = keel::min(sx0, sx1);
                const keel::f32 ry_px = keel::min(sy_base, sy1);
                const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));
                const keel::f32 rh = keel::max(0.5f, keel::abs(sy1 - sy_base));
                canvas.DrawRoundRect(guikit::Rect(rx, ry_px, rw, rh), 0.0f, fill_col, stroke_col, sw);
            }
            break;
        }

        case WireChartKind::Histogram2: {
            if (s.is_3d) break; // 3D `bar3` mode handled in Surface3DRenderer
            const keel::usize nbx = keel::as<keel::usize>(s.grid_rows);
            const keel::usize nby = keel::as<keel::usize>(s.grid_cols);
            if (nbx == 0u || nby == 0u || s.aux1.size() < nbx + 1u || s.aux2.size() < nby + 1u || s.z.size() < nbx * nby) {
                break;
            }

            const keel::f64 clo = ax.c_lo;
            const keel::f64 chi = (ax.c_hi > ax.c_lo) ? ax.c_hi : (s.c_max > s.c_min ? s.c_max : (clo + 1.0));
            const guikit::Color stroke_col = (s.edge_mode == WireColorMode::None)
                ? guikit::Color(0u, 0u, 0u, 0u)
                : resolveFigureSubtleStroke(fig_bg, 70u);

            for (keel::usize r = 0u; r < nbx; ++r) {
                const keel::f64 xe0 = s.aux1[r];
                const keel::f64 xe1 = s.aux1[r + 1u];
                const keel::f32 sx0 = TickEngine::dataToScreenX(xe0, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sx1 = TickEngine::dataToScreenX(xe1, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                if (!keel::is_finite(sx0) || !keel::is_finite(sx1)) continue;
                const keel::f32 rx = keel::min(sx0, sx1);
                const keel::f32 rw = keel::max(1.0f, keel::abs(sx1 - sx0));

                for (keel::usize c = 0u; c < nby; ++c) {
                    const keel::f64 val = s.z[r * nby + c];
                    if (!keel::is_finite(val) || val <= 0.0) continue;
                    const keel::f64 ye0 = s.aux2[c];
                    const keel::f64 ye1 = s.aux2[c + 1u];
                    const keel::f32 sy0 = TickEngine::dataToScreenY(ye0, y_lo, y_hi, y_log, ax.y_reverse, pr);
                    const keel::f32 sy1 = TickEngine::dataToScreenY(ye1, y_lo, y_hi, y_log, ax.y_reverse, pr);
                    if (!keel::is_finite(sy0) || !keel::is_finite(sy1)) continue;
                    const keel::f32 ry_px = keel::min(sy0, sy1);
                    const keel::f32 rh = keel::max(1.0f, keel::abs(sy1 - sy0));

                    const guikit::Color fc = sampleColormapLut(ax.colormap_lut.as_ref(), val, clo, chi, 235u);
                    canvas.DrawRoundRect(guikit::Rect(rx, ry_px, rw, rh), 0.0f, fc, stroke_col, stroke_col.a > 0u ? 0.5f : 0.0f);
                }
            }
            break;
        }

        case WireChartKind::BoxChart: {
            if (s.boxes.empty()) break;
            const WireRgb base_rgb = (s.face_mode == WireColorMode::Fixed) ? s.face_color : s.color;
            const guikit::Color box_fill = toGuiColor(base_rgb, 75u);
            const guikit::Color box_stroke = toGuiColor(base_rgb, 245u);
            const guikit::Color whisker_col = resolveFigureInk(fig_bg).WithAlpha(225u);
            const keel::f32 lw = keel::max(1.1f, s.line_width);

            for (keel::usize bi = 0u; bi < s.boxes.size(); ++bi) {
                const WireBoxSummary& b = s.boxes[bi];
                const keel::f64 hw = keel::max(0.05, b.box_width * 0.5);
                const keel::f32 sx_mid = TickEngine::dataToScreenX(b.x_pos, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sx0 = TickEngine::dataToScreenX(b.x_pos - hw, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sx1 = TickEngine::dataToScreenX(b.x_pos + hw, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sy_q1 = TickEngine::dataToScreenY(b.q1, y_lo, y_hi, y_log, ax.y_reverse, pr);
                const keel::f32 sy_med = TickEngine::dataToScreenY(b.median, y_lo, y_hi, y_log, ax.y_reverse, pr);
                const keel::f32 sy_q3 = TickEngine::dataToScreenY(b.q3, y_lo, y_hi, y_log, ax.y_reverse, pr);
                const keel::f32 sy_wlo = TickEngine::dataToScreenY(b.whisker_lo, y_lo, y_hi, y_log, ax.y_reverse, pr);
                const keel::f32 sy_whi = TickEngine::dataToScreenY(b.whisker_hi, y_lo, y_hi, y_log, ax.y_reverse, pr);
                if (!keel::is_finite(sx_mid) || !keel::is_finite(sy_q1) || !keel::is_finite(sy_q3)) continue;

                const keel::f32 rx = keel::min(sx0, sx1);
                const keel::f32 rw = keel::max(4.0f, keel::abs(sx1 - sx0));
                const keel::f32 cap_hw = keel::max(3.0f, rw * 0.28f);

                // Whiskers + end caps
                if (keel::is_finite(sy_whi)) {
                    MarkerPainter::drawStyledSegment(canvas, {sx_mid, sy_q3}, {sx_mid, sy_whi}, WireLineStyle::Dashed, whisker_col, 1.1f);
                    canvas.DrawLine({sx_mid - cap_hw, sy_whi}, {sx_mid + cap_hw, sy_whi}, whisker_col, 1.25f);
                }
                if (keel::is_finite(sy_wlo)) {
                    MarkerPainter::drawStyledSegment(canvas, {sx_mid, sy_q1}, {sx_mid, sy_wlo}, WireLineStyle::Dashed, whisker_col, 1.1f);
                    canvas.DrawLine({sx_mid - cap_hw, sy_wlo}, {sx_mid + cap_hw, sy_wlo}, whisker_col, 1.25f);
                }

                // Interquartile box [Q1, Q3]
                const keel::f32 box_top = keel::min(sy_q1, sy_q3);
                const keel::f32 box_h = keel::max(2.0f, keel::abs(sy_q3 - sy_q1));
                canvas.DrawRoundRect(guikit::Rect(rx, box_top, rw, box_h), 1.0f, box_fill, box_stroke, lw);

                // Median bar
                if (keel::is_finite(sy_med)) {
                    canvas.DrawLine({rx, sy_med}, {rx + rw, sy_med}, guikit::Color(217u, 83u, 25u, 255u), lw + 0.8f);
                }

                // Outliers
                for (keel::usize oi = 0u; oi < b.outliers.size(); ++oi) {
                    const keel::f32 sy_out = TickEngine::dataToScreenY(b.outliers[oi], y_lo, y_hi, y_log, ax.y_reverse, pr);
                    if (keel::is_finite(sy_out)) {
                        MarkerPainter::drawMarker(
                            canvas,
                            {sx_mid, sy_out},
                            s.marker.empty() ? keel::StringRef("o") : s.marker.as_ref(),
                            2.8f,
                            box_stroke,
                            true,
                            guikit::Color(0u, 0u, 0u, 0u),
                            false,
                            1.15f
                        );
                    }
                }
            }
            break;
        }

        default:
            break;
        }
    }

    canvas.PopClip();
}

} // namespace numkit::ide
