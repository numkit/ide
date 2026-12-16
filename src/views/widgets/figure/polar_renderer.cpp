#include <numkit/ide/views/widgets/figure/polar_renderer.hpp>

#include <keel/format.h>
#include <keel/math.h>
#include <numkit/ide/views/widgets/figure/marker_painter.hpp>
#include <numkit/ide/views/widgets/figure/tick_engine.hpp>

namespace numkit::ide {

namespace {

// Maps MATLAB polar angle `theta_rad` into screen radians (`0` = +X right, clockwise positive on screen Y-down).
[[nodiscard]] keel::f64 polarThetaToScreenRad(const WireAxesData& ax, keel::f64 theta_rad) noexcept {
    keel::f64 zero_screen = 0.0; // 'right' (East)
    if (ax.theta_zero_loc == "top") {
        zero_screen = -0.5 * keel::kPi;
    } else if (ax.theta_zero_loc == "left") {
        zero_screen = keel::kPi;
    } else if (ax.theta_zero_loc == "bottom") {
        zero_screen = 0.5 * keel::kPi;
    }
    return ax.theta_clockwise ? (zero_screen + theta_rad) : (zero_screen - theta_rad);
}

[[nodiscard]] guikit::Vec2 polarToScreen(
    const WireAxesData& ax,
    keel::f64 theta_rad,
    keel::f64 r_val,
    keel::f64 r_lo,
    keel::f64 r_hi,
    guikit::Vec2 center,
    keel::f32 radius_px
) noexcept {
    const keel::f64 span = keel::max(1e-12, r_hi - r_lo);
    const keel::f64 norm_r = keel::clamp((r_val - r_lo) / span, 0.0, 1.35);
    const keel::f64 scr_ang = polarThetaToScreenRad(ax, theta_rad);
    const keel::f32 rr = keel::as<keel::f32>(norm_r) * radius_px;
    return {
        center.x + rr * keel::as<keel::f32>(keel::cos(scr_ang)),
        center.y + rr * keel::as<keel::f32>(keel::sin(scr_ang))
    };
}

void drawCirclePoly(
    guikit::ICanvas& canvas,
    guikit::Vec2 center,
    keel::f32 radius,
    guikit::Color fill,
    guikit::Color stroke,
    keel::f32 sw
) {
    if (radius <= 0.5f) return;
    constexpr keel::usize kSegs = 72u;
    guikit::VectorPath path;
    path.Reserve(kSegs + 2u, kSegs);
    for (keel::usize i = 0u; i < kSegs; ++i) {
        const keel::f32 a = keel::as<keel::f32>(i) * (6.2831853f / keel::as<keel::f32>(kSegs));
        const guikit::Vec2 p{center.x + radius * keel::cos(a), center.y + radius * keel::sin(a)};
        if (i == 0u) path.MoveTo(p);
        else path.LineTo(p);
    }
    path.Close();
    canvas.DrawPath(path, guikit::PathPaint{
        .fillColor = fill,
        .strokeColor = stroke,
        .strokeWidthPx = sw,
        .renderFill = (fill.a > 0u),
        .renderStroke = (stroke.a > 0u)
    });
}

} // namespace

bool PolarRenderer::screenToPolar(
    guikit::Vec2 pt,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    keel::f64& out_theta_deg,
    keel::f64& out_r
) noexcept {
    const guikit::Rect pr = box.plot_rect;
    const keel::f32 rad_px = 0.5f * keel::min(pr.w, pr.h) - 18.0f;
    if (rad_px <= 4.0f) return false;
    const guikit::Vec2 center{pr.x + pr.w * 0.5f, pr.y + pr.h * 0.5f};
    const keel::f64 dx = keel::as<keel::f64>(pt.x - center.x);
    const keel::f64 dy = keel::as<keel::f64>(pt.y - center.y);
    const keel::f64 dist = keel::sqrt(dx * dx + dy * dy);
    if (dist > keel::as<keel::f64>(rad_px)) return false;

    const keel::f64 scr_ang = keel::atan2(dy, dx);
    keel::f64 zero_screen = 0.0;
    if (ax.theta_zero_loc == "top") zero_screen = -0.5 * keel::kPi;
    else if (ax.theta_zero_loc == "left") zero_screen = keel::kPi;
    else if (ax.theta_zero_loc == "bottom") zero_screen = 0.5 * keel::kPi;

    keel::f64 theta_rad = ax.theta_clockwise ? (scr_ang - zero_screen) : (zero_screen - scr_ang);
    while (theta_rad < 0.0) theta_rad += 2.0 * keel::kPi;
    while (theta_rad >= 2.0 * keel::kPi) theta_rad -= 2.0 * keel::kPi;
    out_theta_deg = keel::rad_to_deg(theta_rad);
    out_r = state.r_lo + (dist / keel::as<keel::f64>(rad_px)) * keel::max(1e-12, state.r_hi - state.r_lo);
    return true;
}

void PolarRenderer::drawPolarAxes(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    bool is_active_axes,
    guikit::Color fig_bg,
    guikit::Color active_accent
) {
    const guikit::Rect pr = box.plot_rect;
    const keel::f32 rad_px = 0.5f * keel::min(pr.w, pr.h) - 18.0f;
    if (rad_px <= 8.0f) return;

    const guikit::Vec2 center{pr.x + pr.w * 0.5f, pr.y + pr.h * 0.5f};
    const bool dark = isDarkFigureSurface(fig_bg);
    const guikit::Color disc_bg = dark ? guikit::Color(22u, 26u, 33u, 255u) : guikit::Color::DefaultLightInk();
    const guikit::Color grid_col = resolveFigureSubtleStroke(disc_bg, 38u);
    const guikit::Color rim_col = dark ? guikit::Color(185u, 194u, 208u, 235u) : guikit::Color(38u, 38u, 38u, 235u);
    const guikit::Color txt_col = resolveFigureInk(fig_bg);
    const keel::f32 fs = keel::clamp(ax.font_size, 8.5f, 14.0f);

    // 1. Disc backdrop
    drawCirclePoly(canvas, center, rad_px, disc_bg, guikit::Color(0u, 0u, 0u, 0u), 0.0f);

    // 2. Radial rings (`RGrid`) & angular spokes (`ThetaGrid`)
    const ComputedPolarTicks pticks = TickEngine::computePolar(
        state.r_lo,
        state.r_hi,
        rad_px,
        ax.r_ticks.as_ref(),
        ax.theta_ticks.as_ref(),
        ax.theta_tick_labels.as_ref()
    );
    const keel::f64 r_span = keel::max(1e-12, state.r_hi - state.r_lo);

    if (ax.y_grid) {
        for (keel::usize i = 0u; i < pticks.r_values.size(); ++i) {
            const keel::f64 rv = pticks.r_values[i];
            const keel::f32 rr = keel::as<keel::f32>((rv - state.r_lo) / r_span) * rad_px;
            if (rr > 1.5f && rr < rad_px - 1.0f) {
                drawCirclePoly(canvas, center, rr, guikit::Color(0u, 0u, 0u, 0u), grid_col, 0.85f);
            }
        }
    }

    if (ax.x_grid) {
        for (keel::usize i = 0u; i < pticks.theta_deg.size(); ++i) {
            const guikit::Vec2 rim_pt = polarToScreen(ax, keel::deg_to_rad(pticks.theta_deg[i]), state.r_hi, state.r_lo, state.r_hi, center, rad_px);
            canvas.DrawLine(center, rim_pt, grid_col, 0.85f);
        }
    }

    // 3. Polar Data Series (`polarplot`, `polarscatter`, `polarhistogram`, `stem`, `text`)
    const keel::f64 clo = ax.c_lo;
    const keel::f64 chi = (ax.c_hi > ax.c_lo) ? ax.c_hi : (clo + 1.0);
    keel::Array<guikit::Vec2> pts;

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const WireSeriesData& s = ax.series[si];
        if (!s.visible) continue;

        if (s.kind == WireChartKind::Line || s.kind == WireChartKind::Stairs) {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) continue;
            const guikit::Color lcol = toGuiColor(s.color, 245u);
            const keel::f32 lw = keel::max(1.0f, s.line_width);
            pts.clear();
            pts.reserve(n);

            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 th = s.x[i];
                const keel::f64 rv = s.y[i];
                if (!keel::is_finite(th) || !keel::is_finite(rv)) {
                    if (pts.size() >= 2u && s.line_style != WireLineStyle::None) {
                        MarkerPainter::drawStyledPolyline(canvas, pts.as_ref(), s.line_style, lcol, lw);
                    }
                    pts.clear();
                    continue;
                }
                if (rv < state.r_lo) continue;
                pts.push_back(polarToScreen(ax, th, keel::min(rv, state.r_hi), state.r_lo, state.r_hi, center, rad_px));
            }
            if (pts.size() >= 2u && s.line_style != WireLineStyle::None) {
                MarkerPainter::drawStyledPolyline(canvas, pts.as_ref(), s.line_style, lcol, lw);
            }
            if (!s.marker.empty()) {
                const bool fill_mk = (s.marker_face_mode == WireColorMode::Fixed || s.marker_face_mode == WireColorMode::Auto);
                const guikit::Color mf = (s.marker_face_mode == WireColorMode::Fixed) ? toGuiColor(s.marker_face_color) : lcol;
                const keel::usize stride = (s.decimated && n > 256u) ? (n / 128u) : 1u;
                for (keel::usize i = 0u; i < n; i += stride) {
                    if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || s.y[i] < state.r_lo || s.y[i] > state.r_hi) continue;
                    const guikit::Vec2 mp = polarToScreen(ax, s.x[i], s.y[i], state.r_lo, state.r_hi, center, rad_px);
                    MarkerPainter::drawMarker(canvas, mp, s.marker.as_ref(), 0.5f * s.marker_size, lcol, true, mf, fill_mk, lw);
                }
            }
        } else if (s.kind == WireChartKind::Scatter) {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            const keel::StringRef mk = s.marker.empty() ? keel::StringRef("o") : s.marker.as_ref();
            const keel::u8 alpha = keel::as<keel::u8>(
                keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(30), keel::i64(255))
            );
            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || s.y[i] < state.r_lo || s.y[i] > state.r_hi) continue;
                const guikit::Vec2 mp = polarToScreen(ax, s.x[i], s.y[i], state.r_lo, state.r_hi, center, rad_px);
                keel::f32 diam = keel::clamp(s.marker_size, 3.0f, 36.0f);
                if (i < s.sizes.size() && keel::is_finite(s.sizes[i]) && s.sizes[i] > 0.0) {
                    diam = keel::clamp(keel::as<keel::f32>(keel::sqrt(s.sizes[i])) * 1.15f, 2.0f, 52.0f);
                }
                guikit::Color pc = toGuiColor(s.color, alpha);
                if (s.cdata_cols == 1u && i < s.cdata.size()) {
                    pc = sampleColormapLut(ax.colormap_lut.as_ref(), s.cdata[i], clo, chi, alpha);
                }
                MarkerPainter::drawMarker(
                    canvas,
                    mp,
                    mk,
                    0.5f * diam,
                    pc,
                    s.marker_edge_mode != WireColorMode::None,
                    guikit::Color(pc.r, pc.g, pc.b, keel::as<keel::u8>((keel::as<keel::u32>(alpha) * 185u) / 255u)),
                    s.marker_face_mode != WireColorMode::None,
                    keel::max(1.0f, s.line_width)
                );
            }
        } else if (s.kind == WireChartKind::Histogram) {
            const keel::usize nbins = s.y.size();
            if (nbins == 0u || s.aux1.size() < nbins + 1u) continue;
            const keel::u8 alpha = keel::as<keel::u8>(
                keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(40), keel::i64(235))
            );
            const guikit::Color fc = toGuiColor((s.face_mode == WireColorMode::Fixed) ? s.face_color : s.color, alpha);
            const guikit::Color ec = (s.edge_mode == WireColorMode::None) ? guikit::Color(0u, 0u, 0u, 0u) : toGuiColor(s.edge_color, 230u);

            guikit::VectorPath wedge;
            for (keel::usize b = 0u; b < nbins; ++b) {
                const keel::f64 th0 = s.aux1[b];
                const keel::f64 th1 = s.aux1[b + 1u];
                const keel::f64 cnt = s.y[b];
                if (!keel::is_finite(th0) || !keel::is_finite(th1) || !keel::is_finite(cnt) || cnt <= state.r_lo) continue;

                const keel::f64 r_top = keel::min(cnt, state.r_hi);
                const keel::usize arc_steps = keel::max<keel::usize>(4u, keel::as<keel::usize>(keel::ceil(keel::abs(th1 - th0) * 18.0)));
                wedge.Clear();
                wedge.MoveTo(center);
                for (keel::usize k = 0u; k <= arc_steps; ++k) {
                    const keel::f64 t = keel::as<keel::f64>(k) / keel::as<keel::f64>(arc_steps);
                    wedge.LineTo(polarToScreen(ax, th0 + (th1 - th0) * t, r_top, state.r_lo, state.r_hi, center, rad_px));
                }
                wedge.Close();
                canvas.DrawPath(wedge, guikit::PathPaint{
                    .fillColor = fc,
                    .strokeColor = ec,
                    .strokeWidthPx = keel::max(0.75f, s.line_width),
                    .renderFill = true,
                    .renderStroke = (ec.a > 0u)
                });
            }
        } else if (s.kind == WireChartKind::Stem) {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            const guikit::Color col = toGuiColor(s.color, 240u);
            for (keel::usize i = 0u; i < n; ++i) {
                if (!keel::is_finite(s.x[i]) || !keel::is_finite(s.y[i]) || s.y[i] < state.r_lo) continue;
                const guikit::Vec2 tip = polarToScreen(ax, s.x[i], keel::min(s.y[i], state.r_hi), state.r_lo, state.r_hi, center, rad_px);
                canvas.DrawLine(center, tip, col, keel::max(1.0f, s.line_width));
                MarkerPainter::drawMarker(canvas, tip, s.marker.empty() ? keel::StringRef("o") : s.marker.as_ref(), 0.5f * s.marker_size, col, true, col, false, 1.2f);
            }
        }
    }

    // 4. Outer rim, angular degree labels & radial tick labels
    drawCirclePoly(canvas, center, rad_px, guikit::Color(0u, 0u, 0u, 0u), rim_col, keel::max(1.0f, ax.line_width));
    if (is_active_axes) {
        drawCirclePoly(canvas, center, rad_px + 2.0f, guikit::Color(0u, 0u, 0u, 0u), active_accent.WithAlpha(150u), 1.2f);
    }

    for (keel::usize i = 0u; i < pticks.theta_deg.size(); ++i) {
        const keel::f64 deg = pticks.theta_deg[i];
        const guikit::Vec2 lp = polarToScreen(ax, keel::deg_to_rad(deg), state.r_hi, state.r_lo, state.r_hi, center, rad_px + 13.0f);
        const keel::StringRef lbl = (i < pticks.theta_labels.size())
            ? pticks.theta_labels[i].as_ref()
            : keel::StringRef{};
        if (!lbl.empty()) {
            const keel::f32 tfs = fs * 0.92f;
            const keel::f32 tbw = keel::max(48.0f, canvas.MeasureText(lbl, tfs).x + 6.0f);
            const keel::f32 tbh = keel::max(16.0f, tfs * 1.35f);
            canvas.DrawTextBox(lbl, guikit::Rect(lp.x - tbw * 0.5f, lp.y - tbh * 0.5f, tbw, tbh), tfs, txt_col, 0.5f, 0.5f);
        }
    }

    const keel::f64 r_lbl_rad = keel::deg_to_rad(ax.r_axis_deg);
    for (keel::usize i = 0u; i < pticks.r_values.size() && i < pticks.r_labels.size(); ++i) {
        const keel::f64 rv = pticks.r_values[i];
        if (rv <= state.r_lo + r_span * 0.04) continue;
        const guikit::Vec2 rp = polarToScreen(ax, r_lbl_rad, rv, state.r_lo, state.r_hi, center, rad_px);
        const keel::StringRef rlbl = pticks.r_labels[i].as_ref();
        const keel::f32 rfs = fs * 0.86f;
        const keel::f32 rbw = keel::max(54.0f, canvas.MeasureText(rlbl, rfs).x + 6.0f);
        const keel::f32 rbh = keel::max(16.0f, rfs * 1.35f);
        canvas.DrawTextBox(rlbl, guikit::Rect(rp.x + 3.0f, rp.y - rbh * 0.5f, rbw, rbh), rfs, txt_col, 0.0f, 0.5f);
    }

    // 5. Polar Title
    if (!ax.title.empty()) {
        canvas.DrawTextBoxStyled(
            ax.title.as_ref(),
            guikit::Rect(pr.x - 40.0f, pr.y - 26.0f, pr.w + 80.0f, 20.0f),
            fs * 1.12f,
            txt_col,
            guikit::FontStyle::Bold,
            0.5f,
            0.5f
        );
    }
}

} // namespace numkit::ide
