#include <numkit/ide/views/widgets/figure/figures_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/display/canvas_widget.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/address_bar.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <keel/hash.h>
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

void drawBasicLegend(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const ResolvedAxesBox& box,
    guikit::Color fig_bg
) {
    if (!box.has_legend || ax.legend_entries.empty()) return;
    const guikit::Rect lr = box.legend_rect;
    const bool dark = isDarkFigureSurface(fig_bg);
    const guikit::Color bg = dark ? guikit::Color(28u, 34u, 45u, 238u) : guikit::Color::DefaultLightInk().WithAlpha(240u);
    const guikit::Color border = ax.legend_box_on
        ? (dark ? guikit::Color(90u, 102u, 122u, 220u) : guikit::Color(60u, 60u, 60u, 200u))
        : guikit::Color(0u, 0u, 0u, 0u);
    const guikit::Color fg = resolveFigureInk(fig_bg);
    const guikit::Color fg_muted = fg.WithAlpha(140u);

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
    const guikit::Color fg = resolveFigureInk(fig_bg);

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
        const keel::StringRef lbl = ct.major_labels[i].as_ref();
        const keel::f32 bw = keel::max(54.0f, canvas.MeasureText(lbl, fs).x + 6.0f);
        if (box.colorbar_horizontal) {
            const keel::f32 sx = TickEngine::dataToScreenX(ct.major_values[i], ax.c_lo, ax.c_hi, false, false, cr);
            canvas.DrawLine(guikit::Vec2(sx, cr.Bottom()), guikit::Vec2(sx, cr.Bottom() - 4.0f), fg, 1.0f);
            canvas.DrawTextBox(lbl, guikit::Rect(sx - bw * 0.5f, cr.Bottom() + 2.0f, bw, fs + 4.0f), fs, fg, 0.5f, 0.5f);
        } else {
            const keel::f32 sy = TickEngine::dataToScreenY(ct.major_values[i], ax.c_lo, ax.c_hi, false, false, cr);
            canvas.DrawLine(guikit::Vec2(cr.Right(), sy), guikit::Vec2(cr.Right() - 4.0f, sy), fg, 1.0f);
            canvas.DrawTextBox(lbl, guikit::Rect(cr.Right() + 4.0f, sy - fs * 0.65f, bw, fs * 1.3f), fs, fg, 0.0f, 0.5f);
        }
    }
}

void drawDataTipCallout(
    guikit::ICanvas& canvas,
    const guikit::UiTheme& theme,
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
    const guikit::Color dot_ring = guikit::Color::BestTextColor(accent).WithAlpha(245u);
    canvas.DrawRoundRect(guikit::Rect(pt.x - 4.5f, pt.y - 4.5f, 9.0f, 9.0f), 4.5f, accent, dot_ring, 1.5f);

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
    const guikit::Color card_bg = theme.palette.surfaceElevated.WithAlpha(is_pinned ? 246u : 232u);
    const guikit::Color card_stroke = theme.EnsureReadableAccent(accent, card_bg, 2.5f);
    const guikit::Color text_hi = theme.palette.textPrimary;
    const guikit::Color text_lo = theme.palette.textSecondary;
    const keel::f32 card_radius = theme.GetRadius(guikit::UiSize::Sm);
    canvas.DrawRoundRect(card_r, card_radius, card_bg, card_stroke, is_pinned ? 1.5f : 1.0f);
    canvas.DrawTextBoxStyled(line1.as_ref(), guikit::Rect(card_r.x + 8.0f, card_r.y + 4.0f, card_r.w - 14.0f, 15.0f), fs, text_hi, guikit::FontStyle::Monospace, 0.0f, 0.5f);
    canvas.DrawTextBoxStyled(line2.as_ref(), guikit::Rect(card_r.x + 8.0f, card_r.y + 19.0f, card_r.w - 14.0f, 15.0f), fs, text_lo, guikit::FontStyle::Monospace, 0.0f, 0.5f);
    if (!line3.empty()) {
        canvas.DrawTextBoxStyled(line3.as_ref(), guikit::Rect(card_r.x + 8.0f, card_r.y + 34.0f, card_r.w - 14.0f, 15.0f), fs, text_lo, guikit::FontStyle::Monospace, 0.0f, 0.5f);
    }
}

void drawBaseFigureScene(
    guikit::ICanvas& canvas,
    guikit::Rect bounds,
    const FigureViewResponse& fig_data,
    keel::ArrayRef<AxesInteractiveState> axes_states,
    keel::ArrayRef<ResolvedAxesBox> layout_boxes,
    guikit::Rect super_title_rect,
    keel::i32 active_axes_id,
    keel::i32 focused_axes_id = -1,
    guikit::Color active_accent = guikit::Color(0u, 122u, 204u, 220u)
) {
    const guikit::Color fig_bg = toGuiColor(fig_data.bg_color);
    const guikit::Color super_fg = resolveFigureInk(fig_bg);
    const bool single_focus = (focused_axes_id >= 0) && (fig_data.axes.size() > 1u);

    canvas.DrawRect(bounds, fig_bg);

    if (!single_focus && !fig_data.super_title.empty() && super_title_rect.w > 4.0f) {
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
        if (box.plot_rect.w < 2.0f || box.plot_rect.h < 2.0f) {
            continue;
        }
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
        const bool is_active = !single_focus &&
                               (active_axes_id >= 0) &&
                               (fig_data.axes.size() > 1u) &&
                               (ax.node_id == active_axes_id);

        if (ax.polar) {
            PolarRenderer::drawPolarAxes(canvas, ax, *st, box, is_active, fig_bg, active_accent);
        } else if (!ax.is_3d) {
            Cartesian2DRenderer::drawBackdropAndGrids(canvas, ax, *st, box, fig_bg);
            MatrixContourRenderer::drawMatrixAndContourSeries(canvas, ax, *st, box, fig_bg);
            StatisticalRenderer::drawStatisticalSeries(canvas, ax, *st, box, fig_bg);
            Cartesian2DRenderer::drawSignalSeries(canvas, ax, *st, box, fig_bg);
            MatrixContourRenderer::drawScatterAndQuiverSeries(canvas, ax, *st, box);
            Cartesian2DRenderer::drawAxesBorderAndTitles(canvas, ax, *st, box, is_active, fig_bg, active_accent);
        } else {
            Surface3DRenderer::drawAxes3D(canvas, ax, *st, box, is_active, fig_bg, active_accent);
        }

        drawBasicColorbar(canvas, ax, box, fig_bg);
        drawBasicLegend(canvas, ax, box, fig_bg);
    }

    if (single_focus) {
        return;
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
                const keel::f32 afs = keel::clamp(an.font_size, 9.0f, 20.0f);
                const keel::f32 atw = keel::max(24.0f, canvas.MeasureText(an.text.as_ref(), afs).x + 12.0f);
                const keel::f32 ath = afs * 1.35f;
                canvas.DrawTextBox(
                    an.text.as_ref(),
                    guikit::Rect(ax0 - atw * 0.5f, ay0 - ath, atw, ath),
                    afs,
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

[[nodiscard]] constexpr char toLowerAsciiFig(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? keel::as<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] keel::StringRef trimAsciiFig(keel::StringRef s) noexcept {
    keel::usize b = 0u;
    keel::usize e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) {
        ++b;
    }
    while (e > b && (s[e - 1u] == ' ' || s[e - 1u] == '\t' || s[e - 1u] == '\r' || s[e - 1u] == '\n')) {
        --e;
    }
    return s.substr(b, e - b);
}

[[nodiscard]] bool asciiEqualsIgnoreCaseFig(keel::StringRef a, keel::StringRef b) noexcept {
    if (a.size() != b.size()) return false;
    for (keel::usize i = 0u; i < a.size(); ++i) {
        if (toLowerAsciiFig(a[i]) != toLowerAsciiFig(b[i])) return false;
    }
    return true;
}

[[nodiscard]] bool asciiStartsWithIgnoreCaseFig(keel::StringRef s, keel::StringRef prefix) noexcept {
    if (s.size() < prefix.size()) return false;
    return asciiEqualsIgnoreCaseFig(s.substr(0u, prefix.size()), prefix);
}

[[nodiscard]] bool asciiContainsIgnoreCaseFig(keel::StringRef haystack, keel::StringRef needle) noexcept {
    if (needle.empty()) return true;
    if (haystack.size() < needle.size()) return false;
    const keel::usize limit = haystack.size() - needle.size();
    for (keel::usize i = 0u; i <= limit; ++i) {
        if (asciiEqualsIgnoreCaseFig(haystack.substr(i, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool parsePositiveIntFig(keel::StringRef s, keel::i32& out_val) noexcept {
    const keel::StringRef t = trimAsciiFig(s);
    if (t.empty()) return false;
    keel::i64 acc = 0;
    for (keel::usize i = 0u; i < t.size(); ++i) {
        if (t[i] < '0' || t[i] > '9') return false;
        acc = acc * 10 + (t[i] - '0');
        if (acc > 1000000) return false;
    }
    if (acc <= 0) return false;
    out_val = keel::as<keel::i32>(acc);
    return true;
}

[[nodiscard]] bool parsePrefixedNumberFig(
    keel::StringRef s,
    keel::StringRef prefix_a,
    keel::StringRef prefix_b,
    keel::i32& out_num
) noexcept {
    const keel::StringRef t = trimAsciiFig(s);
    if (parsePositiveIntFig(t, out_num)) {
        return true;
    }
    auto tryPrefix = [&](keel::StringRef p) -> bool {
        if (p.empty() || !asciiStartsWithIgnoreCaseFig(t, p)) return false;
        keel::StringRef rest = trimAsciiFig(t.substr(p.size()));
        if (!rest.empty() && rest[0u] == '#') {
            rest = trimAsciiFig(rest.substr(1u));
        }
        // Accept trailing ": Title" after number (e.g. "Figure 1: Ray Path" or "Subplot 2: SubB")
        keel::usize digits_len = 0u;
        while (digits_len < rest.size() && rest[digits_len] >= '0' && rest[digits_len] <= '9') {
            ++digits_len;
        }
        if (digits_len == 0u) return false;
        const keel::StringRef after = trimAsciiFig(rest.substr(digits_len));
        if (!after.empty() && after[0u] != ':' && after[0u] != '-' && after[0u] != '(') {
            return false;
        }
        return parsePositiveIntFig(rest.substr(0u, digits_len), out_num);
    };
    return tryPrefix(prefix_a) || tryPrefix(prefix_b);
}

void collectVisualSubplotOrderView(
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

[[nodiscard]] keel::String formatSubplotSegmentLabel(keel::usize visual_idx, const WireAxesData& ax) {
    if (!ax.title.empty()) {
        return keel::format("Subplot {}: {}", visual_idx + 1u, ax.title);
    }
    if (ax.polar) {
        return keel::format("Subplot {} (Polar)", visual_idx + 1u);
    }
    if (ax.is_3d) {
        return keel::format("Subplot {} (3D)", visual_idx + 1u);
    }
    return keel::format("Subplot {}", visual_idx + 1u);
}

[[nodiscard]] keel::i32 matchFigureInList(
    keel::ArrayRef<WireFigureSummary> figs,
    keel::StringRef query
) noexcept {
    const keel::StringRef q = trimAsciiFig(query);
    if (q.empty()) return -1;

    // 1. Exact display_title or name match
    for (keel::usize i = 0u; i < figs.size(); ++i) {
        if (asciiEqualsIgnoreCaseFig(figs[i].display_title.as_ref(), q) ||
            (!figs[i].name.empty() && asciiEqualsIgnoreCaseFig(figs[i].name.as_ref(), q))) {
            return figs[i].node_id;
        }
    }

    // 2. Numeric figure number ("1", "fig 1", "Figure 1", "Figure 1: ...")
    keel::i32 fig_num = 0;
    if (parsePrefixedNumberFig(q, "figure", "fig", fig_num)) {
        for (keel::usize i = 0u; i < figs.size(); ++i) {
            if (figs[i].number == fig_num) {
                return figs[i].node_id;
            }
        }
    }

    // 3. Case-insensitive substring on display_title / name
    for (keel::usize i = 0u; i < figs.size(); ++i) {
        if (asciiContainsIgnoreCaseFig(figs[i].display_title.as_ref(), q) ||
            (!figs[i].name.empty() && asciiContainsIgnoreCaseFig(figs[i].name.as_ref(), q))) {
            return figs[i].node_id;
        }
    }
    return -1;
}

[[nodiscard]] bool matchSubplotInAxes(
    keel::ArrayRef<WireAxesData> axes,
    keel::StringRef query,
    keel::i32& out_axes_id
) {
    const keel::StringRef q = trimAsciiFig(query);
    if (q.empty() || axes.size() <= 1u) {
        return false;
    }
    if (asciiEqualsIgnoreCaseFig(q, "all") ||
        asciiEqualsIgnoreCaseFig(q, "all subplots") ||
        asciiEqualsIgnoreCaseFig(q, "*")) {
        out_axes_id = -1;
        return true;
    }

    keel::Array<keel::usize> order;
    collectVisualSubplotOrderView(axes, order);

    // 1. Exact formatted label or exact title match
    for (keel::usize k = 0u; k < order.size(); ++k) {
        const WireAxesData& ax = axes[order[k]];
        const keel::String lbl = formatSubplotSegmentLabel(k, ax);
        if (asciiEqualsIgnoreCaseFig(lbl.as_ref(), q) ||
            (!ax.title.empty() && asciiEqualsIgnoreCaseFig(ax.title.as_ref(), q))) {
            out_axes_id = ax.node_id;
            return true;
        }
    }

    // 2. 1-based visual subplot index ("2", "sub 2", "subplot 2", "axes 2")
    keel::i32 sub_num = 0;
    if (parsePrefixedNumberFig(q, "subplot", "sub", sub_num) ||
        parsePrefixedNumberFig(q, "axes", "ax", sub_num)) {
        if (sub_num >= 1 && keel::as<keel::usize>(sub_num) <= order.size()) {
            out_axes_id = axes[order[keel::as<keel::usize>(sub_num - 1)]].node_id;
            return true;
        }
    }

    // 3. Substring match on subplot title or formatted label
    for (keel::usize k = 0u; k < order.size(); ++k) {
        const WireAxesData& ax = axes[order[k]];
        const keel::String lbl = formatSubplotSegmentLabel(k, ax);
        if ((!ax.title.empty() && asciiContainsIgnoreCaseFig(ax.title.as_ref(), q)) ||
            asciiContainsIgnoreCaseFig(lbl.as_ref(), q)) {
            out_axes_id = ax.node_id;
            return true;
        }
    }
    return false;
}

} // namespace

void FiguresView::openOverview() noexcept {
    applyNavEntry(NavEntry{.overview = true, .fig_id = -1, .axes_id = -1}, true);
}

void FiguresView::openFigure(keel::i32 fig_node_id, keel::i32 focused_axes_id) noexcept {
    m_pendingSubplotQuery.clear();
    applyNavEntry(NavEntry{.overview = false, .fig_id = fig_node_id, .axes_id = focused_axes_id}, true);
}

void FiguresView::focusSubplot(keel::i32 axes_node_id) noexcept {
    if (m_targetFigId <= 0) return;
    m_pendingSubplotQuery.clear();
    applyNavEntry(NavEntry{.overview = false, .fig_id = m_targetFigId, .axes_id = axes_node_id}, true);
}

void FiguresView::clearFocusedSubplot() noexcept {
    if (m_overviewActive) return;
    m_pendingSubplotQuery.clear();
    applyNavEntry(NavEntry{.overview = false, .fig_id = m_targetFigId, .axes_id = -1}, true);
}

void FiguresView::goBack() noexcept {
    if (canGoBack()) {
        --m_navIndex;
        applyNavEntry(m_navStack[m_navIndex], false);
    }
}

void FiguresView::goForward() noexcept {
    if (canGoForward()) {
        ++m_navIndex;
        applyNavEntry(m_navStack[m_navIndex], false);
    }
}

void FiguresView::clearFigureDataOnly() noexcept {
    m_targetFigId = -1;
    m_activeAxesId = -1;
    m_focusedAxesId = -1;
    m_pendingSubplotQuery.clear();
    m_hasData = false;
    m_syncedSceneGen = 0u;
    m_axesStates.clear();
    m_layoutBoxes.clear();
    m_pinnedTips.clear();
    m_hasHoverTip = false;
    m_baseCache.invalidate();
}

void FiguresView::clear() noexcept {
    clearFigureDataOnly();
    m_overviewActive = false;
    m_navStack.clear();
    m_navIndex = 0u;
    m_navPendingRecord = false;
    m_addressInput.clear();
}

void FiguresView::applyNavEntry(const NavEntry& entry, bool record_history) noexcept {
    if (entry.overview) {
        m_overviewActive = true;
        m_focusedAxesId = -1;
        m_pendingSubplotQuery.clear();
        m_navPendingRecord = false;
        if (record_history) {
            recordNavHistory(entry);
        }
        return;
    }

    m_overviewActive = false;
    if (m_targetFigId != entry.fig_id) {
        m_targetFigId = entry.fig_id;
        m_syncedSceneGen = 0u;
        m_hasData = false;
        m_axesStates.clear();
        m_layoutBoxes.clear();
        m_pinnedTips.clear();
        m_hasHoverTip = false;
    }
    m_focusedAxesId = entry.axes_id;
    if (entry.axes_id >= 0) {
        m_activeAxesId = entry.axes_id;
    }
    m_baseCache.invalidate();

    if (record_history) {
        if (entry.fig_id > 0) {
            m_navPendingRecord = false;
            recordNavHistory(entry);
        } else {
            m_navPendingRecord = true;
        }
    } else {
        m_navPendingRecord = false;
    }
}

void FiguresView::recordNavHistory(const NavEntry& entry) {
    if (!m_navStack.empty() && m_navIndex < m_navStack.size()) {
        if (m_navStack[m_navIndex].equals(entry)) {
            return;
        }
        while (m_navStack.size() > m_navIndex + 1u) {
            m_navStack.pop_back();
        }
    }
    if (m_navStack.size() >= 64u) {
        m_navStack.erase(0u);
    }
    m_navStack.push_back(entry);
    m_navIndex = m_navStack.size() - 1u;
    ++m_completeRevision;
}

void FiguresView::recordRecentPath(keel::StringRef canonical_path) {
    if (canonical_path.empty()) return;
    if (!m_recentPaths.empty() && m_recentPaths[0u].as_ref() == canonical_path) {
        return;
    }
    keel::Array<keel::String> next;
    next.reserve(keel::min<keel::usize>(16u, m_recentPaths.size() + 1u));
    next.push_back(keel::String::from(canonical_path));
    for (keel::usize i = 0u; i < m_recentPaths.size() && next.size() < 16u; ++i) {
        if (m_recentPaths[i].as_ref() != canonical_path) {
            next.push_back(keel::move(m_recentPaths[i]));
        }
    }
    m_recentPaths = keel::move(next);
}

const FigureViewResponse* FiguresView::figureDataForId(keel::i32 fig_node_id) const noexcept {
    if (fig_node_id <= 0) return nullptr;
    if (m_hasData && m_figData.ok && m_figData.fig_node_id == fig_node_id) {
        return &m_figData;
    }
    return m_gallery.previewFigureData(fig_node_id);
}

void FiguresView::resolvePendingSubplotQuery() noexcept {
    if (m_pendingSubplotQuery.empty() || !m_hasData) {
        return;
    }
    keel::i32 resolved_ax = -1;
    if (matchSubplotInAxes(m_figData.axes.as_ref(), m_pendingSubplotQuery.as_ref(), resolved_ax)) {
        m_focusedAxesId = resolved_ax;
        if (resolved_ax >= 0) {
            m_activeAxesId = resolved_ax;
        }
        m_baseCache.invalidate();
        if (!m_navStack.empty() && m_navIndex < m_navStack.size() &&
            !m_navStack[m_navIndex].overview && m_navStack[m_navIndex].fig_id == m_targetFigId) {
            m_navStack[m_navIndex].axes_id = m_focusedAxesId;
        }
    }
    m_pendingSubplotQuery.clear();
}

bool FiguresView::navigateAddress(const EngineSession& session, keel::StringRef expr) {
    const keel::StringRef trimmed = trimAsciiFig(expr);
    if (trimmed.empty() ||
        trimmed == "/" ||
        asciiEqualsIgnoreCaseFig(trimmed, "figures") ||
        asciiEqualsIgnoreCaseFig(trimmed, "overview") ||
        asciiEqualsIgnoreCaseFig(trimmed, "all figures")) {
        openOverview();
        return true;
    }

    const auto figs = session.figures();

    // Split on '/' or '>' hierarchy separators
    keel::Array<keel::StringRef> parts;
    keel::usize seg_start = 0u;
    for (keel::usize i = 0u; i < trimmed.size(); ++i) {
        if (trimmed[i] == '/' || trimmed[i] == '>') {
            const keel::StringRef p = trimAsciiFig(trimmed.substr(seg_start, i - seg_start));
            if (!p.empty()) {
                parts.push_back(p);
            }
            seg_start = i + 1u;
        }
    }
    if (seg_start <= trimmed.size()) {
        const keel::StringRef tail = trimAsciiFig(trimmed.substr(seg_start));
        if (!tail.empty()) {
            parts.push_back(tail);
        }
    }

    // Strip optional leading "Figures" root segment
    if (!parts.empty() && asciiEqualsIgnoreCaseFig(parts[0u], "figures")) {
        parts.erase(0u);
        if (parts.empty()) {
            openOverview();
            return true;
        }
    }

    // Compact "N.M" shorthand (e.g. "1.2" -> Figure 1, Subplot 2) when digits-dot-digits
    if (parts.size() == 1u) {
        const keel::StringRef single = parts[0u];
        keel::usize dot_pos = keel::kInvalidIndex;
        bool all_digits_around_dot = true;
        for (keel::usize i = 0u; i < single.size(); ++i) {
            if (single[i] == '.') {
                if (dot_pos != keel::kInvalidIndex || i == 0u || i + 1u >= single.size()) {
                    all_digits_around_dot = false;
                    break;
                }
                dot_pos = i;
            } else if (single[i] < '0' || single[i] > '9') {
                all_digits_around_dot = false;
                break;
            }
        }
        if (all_digits_around_dot && dot_pos != keel::kInvalidIndex) {
            const keel::StringRef lhs = single.substr(0u, dot_pos);
            const keel::StringRef rhs = single.substr(dot_pos + 1u);
            parts.clear();
            parts.push_back(lhs);
            parts.push_back(rhs);
        }
    }

    if (parts.empty()) {
        return false;
    }

    if (parts.size() == 1u) {
        // First check if while inside a multi-subplot figure the user typed a subplot selector ("Subplot 2", "SubB")
        const keel::i32 matched_fig = matchFigureInList(figs, parts[0u]);
        if (matched_fig > 0) {
            openFigure(matched_fig, -1);
            return true;
        }
        if (!m_overviewActive && m_hasData && m_figData.axes.size() > 1u) {
            keel::i32 matched_ax = -1;
            if (matchSubplotInAxes(m_figData.axes.as_ref(), parts[0u], matched_ax)) {
                if (matched_ax < 0) {
                    clearFocusedSubplot();
                } else {
                    focusSubplot(matched_ax);
                }
                return true;
            }
        }
        return false;
    }

    // 2+ parts: <figure> / <subplot>
    const keel::i32 matched_fig = matchFigureInList(figs, parts[0u]);
    if (matched_fig <= 0) {
        return false;
    }
    const keel::StringRef sub_query = parts[1u];
    if (const FigureViewResponse* fdata = figureDataForId(matched_fig)) {
        keel::i32 matched_ax = -1;
        if (fdata->axes.size() <= 1u) {
            openFigure(matched_fig, -1);
            return true;
        }
        if (matchSubplotInAxes(fdata->axes.as_ref(), sub_query, matched_ax)) {
            openFigure(matched_fig, matched_ax);
            return true;
        }
        return false;
    }

    // Target figure's axes aren't cached locally yet -> open figure and resolve subplot as soon as wire view arrives!
    openFigure(matched_fig, -1);
    m_pendingSubplotQuery = keel::String::from(sub_query);
    return true;
}

keel::String FiguresView::buildWindowTitle() const {
    if (m_overviewActive) {
        return keel::String::from("NumKit Figures");
    }
    if (m_hasData && !m_figData.display_title.empty()) {
        if (isSubplotFocused()) {
            keel::Array<keel::usize> order;
            collectVisualSubplotOrderView(m_figData.axes.as_ref(), order);
            for (keel::usize k = 0u; k < order.size(); ++k) {
                const WireAxesData& ax = m_figData.axes[order[k]];
                if (ax.node_id == m_focusedAxesId) {
                    return keel::format("NumKit — Figures ({} / {})", m_figData.display_title, formatSubplotSegmentLabel(k, ax));
                }
            }
        }
        return keel::format("NumKit — Figures ({})", m_figData.display_title);
    }
    return keel::String::from("NumKit Figures");
}

AxesInteractiveState* FiguresView::findOrCreateAxesState(const WireAxesData& ax) {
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

const AxesInteractiveState* FiguresView::findAxesState(keel::i32 axes_node_id) const noexcept {
    for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
        if (m_axesStates[i].axes_node_id == axes_node_id) {
            return &m_axesStates[i];
        }
    }
    return nullptr;
}

const WireAxesData* FiguresView::findWireAxes(keel::i32 axes_node_id) const noexcept {
    for (keel::usize i = 0u; i < m_figData.axes.size(); ++i) {
        if (m_figData.axes[i].node_id == axes_node_id) {
            return &m_figData.axes[i];
        }
    }
    return nullptr;
}

void FiguresView::syncAxesStatesFromWire() {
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
    resolvePendingSubplotQuery();
    if (m_focusedAxesId >= 0 && (m_figData.axes.size() <= 1u || findWireAxes(m_focusedAxesId) == nullptr)) {
        m_focusedAxesId = -1;
    }
    if (m_focusedAxesId >= 0) {
        m_activeAxesId = m_focusedAxesId;
    } else if (m_activeAxesId < 0 || findWireAxes(m_activeAxesId) == nullptr) {
        if (m_figData.current_axes_id >= 0 && findWireAxes(m_figData.current_axes_id) != nullptr) {
            m_activeAxesId = m_figData.current_axes_id;
        } else if (!m_figData.axes.empty()) {
            m_activeAxesId = m_figData.axes[0u].node_id;
        } else {
            m_activeAxesId = -1;
        }
    }
    if (m_navPendingRecord && !m_overviewActive && m_targetFigId > 0) {
        m_navPendingRecord = false;
        recordNavHistory(NavEntry{.overview = false, .fig_id = m_targetFigId, .axes_id = m_focusedAxesId});
    }
    ++m_completeRevision;
    m_baseCache.invalidate();
}

void FiguresView::requestViewRefresh(EngineSession& session, bool include_local_overrides) {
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
    FiguresView* self = this;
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

void FiguresView::commitAxesLimitsToEngine(EngineSession& session, AxesInteractiveState& st, const WireAxesData& ax) {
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
    FiguresView* self = this;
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

void FiguresView::commitAxesView3DToEngine(EngineSession& session, AxesInteractiveState& st) {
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
    FiguresView* self = this;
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

void FiguresView::restoreAxesAutoView(EngineSession& session, keel::i32 axes_node_id) {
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
    FiguresView* self = this;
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

void FiguresView::exportToFile(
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
    FiguresView* self = this;
    keel::discard(session.figureExport(req, [alive, self](keel::u32, FigureExportResponse er) {
        if (!*alive) return;
        if (er.ok) {
            self->m_statusBanner = keel::format("Exported '{}' ({}x{})", er.file_path, er.width_px, er.height_px);
        } else {
            self->m_statusBanner = keel::format("Export failed: {}", er.error_msg);
        }
    }));
}

void FiguresView::triggerSaveExportDialog(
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

void FiguresView::render(
    guikit::Context& ui,
    EngineSession& session,
    const FiguresViewOptions& opts
) {
    const auto figs = session.figures();

    // Auto-pick current figure when in Figure mode, or fall back to Figures overview when 0 figures exist
    if (!m_overviewActive) {
        if (session.isConnected() && !figs.empty()) {
            bool target_exists = false;
            for (keel::usize i = 0u; i < figs.size(); ++i) {
                if (figs[i].node_id == m_targetFigId) {
                    target_exists = true;
                    break;
                }
            }
            if (!target_exists) {
                const bool initial_auto = (m_targetFigId <= 0);
                m_targetFigId = (session.currentFigureId() > 0) ? session.currentFigureId() : figs[0u].node_id;
                if (!initial_auto) {
                    m_focusedAxesId = -1;
                }
                m_syncedSceneGen = 0u;
                m_hasData = false;
            }
            if ((m_navPendingRecord || m_navStack.empty()) && m_targetFigId > 0) {
                m_navPendingRecord = false;
                recordNavHistory(NavEntry{.overview = false, .fig_id = m_targetFigId, .axes_id = m_focusedAxesId});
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
        } else if (session.isConnected() && figs.empty()) {
            clearFigureDataOnly();
            m_overviewActive = true;
            if (m_navStack.empty()) {
                recordNavHistory(NavEntry{.overview = true, .fig_id = -1, .axes_id = -1});
            }
        }
    } else {
        if (session.isConnected() && figs.empty() && (m_hasData || m_targetFigId > 0)) {
            clearFigureDataOnly();
        }
        if (m_navStack.empty()) {
            recordNavHistory(NavEntry{.overview = true, .fig_id = -1, .axes_id = -1});
        }
    }

    // Debounced wheel-zoom commit + server M4 LOD refresh
    if (!m_overviewActive && m_wheelLodPending && (ui.GetCurrentTimeSec() - m_lastWheelSec) >= 0.09) {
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

    // Resolve current figure display title & visual subplot ordering for AddressBar
    keel::StringRef fig_title = "Figure";
    if (!m_overviewActive) {
        if (m_hasData && !m_figData.display_title.empty()) {
            fig_title = m_figData.display_title.as_ref();
        } else {
            for (keel::usize i = 0u; i < figs.size(); ++i) {
                if (figs[i].node_id == m_targetFigId && !figs[i].display_title.empty()) {
                    fig_title = figs[i].display_title.as_ref();
                    break;
                }
            }
        }
    }

    keel::Array<keel::usize> visual_axes_order;
    if (!m_overviewActive && m_hasData && m_figData.axes.size() > 1u) {
        collectVisualSubplotOrderView(m_figData.axes.as_ref(), visual_axes_order);
    }

    const bool subplot_focused = isSubplotFocused();

    // Hierarchical keyboard navigation (`Alt+Left`, `Alt+Right`, `Alt+Up`, and `Escape` out of subplot focus)
    if (!ui.WantsTextInput() && !ui.GetOpenPopupId().IsValid() && m_dragMode == DragMode::None) {
        if (canGoBack() &&
            ui.ConsumeShortcut(guikit::KeyChord(guikit::Key::Left, guikit::KeyModifiers{.alt = true}))) {
            goBack();
        } else if (canGoForward() &&
                   ui.ConsumeShortcut(guikit::KeyChord(guikit::Key::Right, guikit::KeyModifiers{.alt = true}))) {
            goForward();
        } else if (!m_overviewActive &&
                   ui.ConsumeShortcut(guikit::KeyChord(guikit::Key::Up, guikit::KeyModifiers{.alt = true}))) {
            if (subplot_focused) {
                clearFocusedSubplot();
            } else {
                openOverview();
            }
        } else if (subplot_focused && ui.ConsumeKey(guikit::Key::Escape)) {
            clearFocusedSubplot();
        }
    }

    const bool cur_subplot_focused = isSubplotFocused();
    const keel::i32 effective_focused_axes_id = cur_subplot_focused ? m_focusedAxesId : -1;
    keel::usize focused_visual_idx = 0u;
    keel::String focused_subplot_label{};
    if (cur_subplot_focused) {
        for (keel::usize k = 0u; k < visual_axes_order.size(); ++k) {
            const WireAxesData& ax = m_figData.axes[visual_axes_order[k]];
            if (ax.node_id == m_focusedAxesId) {
                focused_visual_idx = k;
                focused_subplot_label = formatSubplotSegmentLabel(k, ax);
                break;
            }
        }
    }

    const keel::String canonical_addr = m_overviewActive
        ? keel::String::from("Figures")
        : (cur_subplot_focused && !focused_subplot_label.empty()
               ? keel::format("{} / {}", fig_title, focused_subplot_label)
               : keel::String::from(fig_title));
    if (m_overviewActive || m_hasData) {
        recordRecentPath(canonical_addr.as_ref());
    }

    auto dispatchPopout = [&](keel::i32 fid, keel::i32 aid, bool ov) {
        if (opts.on_popout_state) {
            opts.on_popout_state(fid, aid, ov);
        } else if (opts.on_popout) {
            opts.on_popout(ov ? -1 : fid);
        }
    };

    if (auto shell = guikit::Card(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .border = opts.border,
        .surface = guikit::SurfaceRole::Flat,
        .clipChildren = true
    })) {
        // ── 1. Top Window / Modal Title Bar (clean left brand, no duplicated center title) ──
        if (opts.show_title_bar) {
            if (auto hb = guikit::HeaderBar(ui, {
                .title = "Figures",
                .icon = guikit::Icon::LineChart(),
                .showWindowTitle = false,
                .centerTitle = false,
                .showWindowControls = opts.bind_to_window,
                .bindToWindow = opts.bind_to_window,
                .allowDrag = opts.bind_to_window,
                .allowDoubleClickMaximize = opts.bind_to_window,
                .size = guikit::UiSize::Sm
            })) {
                hb.Spacer();

                if (!opts.bind_to_window) {
                    const guikit::Vec2 mouse_pos = ui.GetMousePos();
                    bool on_action_btn = false;

                    if (opts.show_popout_button) {
                        const guikit::Response btn = guikit::Button(ui, {
                            .icon = guikit::Icon::ExternalLink(),
                            .square = true,
                            .tooltip = "Open Figures in separate window",
                            .disabled = !session.isConnected(),
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || btn.hovered || btn.clicked || btn.rect.Contains(mouse_pos);
                        if (btn.clicked) {
                            dispatchPopout(
                                m_overviewActive ? -1 : m_targetFigId,
                                effective_focused_axes_id,
                                m_overviewActive
                            );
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

        // ── 2. Hierarchical AddressBar Navigation Row (`[←] [→] [↑] + Figures > Figure N > Subplot K`) ──
        if (auto nav_row = guikit::Box(ui, {
            .direction = guikit::FlexDirection::Row,
            .gap = 4.0f,
            .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Fit,
            .background = guikit::StateColor{pal.surface}
        })) {
            if (guikit::Button(ui, {
                .icon = guikit::Icon::ArrowLeft(),
                .square = true,
                .tooltip = "Back (Alt+Left)",
                .disabled = !canGoBack(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                goBack();
            }

            if (guikit::Button(ui, {
                .icon = guikit::Icon::ArrowRight(),
                .square = true,
                .tooltip = "Forward (Alt+Right)",
                .disabled = !canGoForward(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                goForward();
            }

            if (guikit::Button(ui, {
                .icon = guikit::Icon::ArrowUp(),
                .square = true,
                .tooltip = cur_subplot_focused ? "Show all subplots (Alt+Up)" : "Open Figures overview (Alt+Up)",
                .disabled = m_overviewActive,
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                if (cur_subplot_focused) {
                    clearFocusedSubplot();
                } else {
                    openOverview();
                }
            }

            keel::Array<guikit::AddressBarSegment> seg_views;
            seg_views.reserve(3u);
            if (opts.show_fig_switcher || m_overviewActive) {
                seg_views.push_back(guikit::AddressBarSegment{
                    .text = "Figures",
                    .tooltip = m_overviewActive ? "Figures overview" : "Open Figures overview",
                    .openChildrenOnClick = m_overviewActive && !figs.empty()
                });
            }
            if (!m_overviewActive && m_targetFigId > 0) {
                seg_views.push_back(guikit::AddressBarSegment{
                    .text = fig_title,
                    .tooltip = cur_subplot_focused ? "Show all subplots in figure" : fig_title
                });
                if (cur_subplot_focused && !focused_subplot_label.empty()) {
                    seg_views.push_back(guikit::AddressBarSegment{
                        .text = focused_subplot_label.as_ref()
                    });
                }
            }

            const bool has_multi_subplots = !m_overviewActive && (visual_axes_order.size() > 1u);
            const bool last_has_children = m_overviewActive
                ? !figs.empty()
                : (!cur_subplot_focused && has_multi_subplots);

            keel::Array<guikit::AddressBarHistoryItem> hist_views;
            hist_views.reserve(m_recentPaths.size());
            for (keel::usize i = 0u; i < m_recentPaths.size(); ++i) {
                hist_views.push_back(guikit::AddressBarHistoryItem{
                    .text = m_recentPaths[i].as_ref()
                });
            }

            const keel::usize root_offset = (opts.show_fig_switcher || m_overviewActive) ? 1u : 0u;

            const guikit::AddressBarResult bar = guikit::AddressBar(
                ui,
                m_addressInput,
                seg_views.as_ref(),
                hist_views.as_ref(),
                guikit::AddressBarCallbacks{
                    .onChildren = [this, &session, figs, &visual_axes_order, root_offset](
                        keel::usize seg_idx,
                        keel::Array<guikit::AddressBarEntry>& out
                    ) {
                        if (root_offset > 0u && seg_idx == 0u) {
                            out.reserve(figs.size());
                            const keel::i32 gcf_id = session.currentFigureId();
                            for (keel::usize i = 0u; i < figs.size(); ++i) {
                                const WireFigureSummary& f = figs[i];
                                const FigureViewResponse* cached = figureDataForId(f.node_id);
                                const keel::usize ax_cnt = (cached != nullptr)
                                    ? cached->axes.size()
                                    : keel::as<keel::usize>(f.axes_count);
                                keel::String suffix_str{};
                                if (f.node_id == gcf_id && ax_cnt > 1u) {
                                    suffix_str = keel::format("gcf · {} subplots", ax_cnt);
                                } else if (f.node_id == gcf_id) {
                                    suffix_str = keel::String::from("gcf");
                                } else if (ax_cnt > 1u) {
                                    suffix_str = keel::format("{} subplots", ax_cnt);
                                }
                                out.push_back(guikit::AddressBarEntry{
                                    .text = f.display_title.clone(),
                                    .value = keel::format("fig:{}", f.node_id),
                                    .suffix = keel::move(suffix_str),
                                    .active = (!m_overviewActive && f.node_id == m_targetFigId)
                                });
                            }
                            return;
                        }

                        const keel::usize rel_idx = seg_idx - root_offset;
                        if (rel_idx == 0u && m_hasData && visual_axes_order.size() > 1u) {
                            out.reserve(visual_axes_order.size() + 1u);
                            out.push_back(guikit::AddressBarEntry{
                                .text = keel::String::from("All Subplots"),
                                .value = keel::String::from("ax:all"),
                                .suffix = keel::format("{} axes", visual_axes_order.size()),
                                .active = (m_focusedAxesId < 0)
                            });
                            for (keel::usize k = 0u; k < visual_axes_order.size(); ++k) {
                                const WireAxesData& ax = m_figData.axes[visual_axes_order[k]];
                                keel::String sub_lbl = formatSubplotSegmentLabel(k, ax);
                                keel::String meta{};
                                if (ax.is_3d) {
                                    meta = keel::String::from("3D");
                                } else if (ax.polar) {
                                    meta = keel::String::from("polar");
                                }
                                out.push_back(guikit::AddressBarEntry{
                                    .text = sub_lbl.clone(),
                                    .value = keel::format("ax:{}", ax.node_id),
                                    .suffix = keel::move(meta),
                                    .active = (m_focusedAxesId == ax.node_id)
                                });
                            }
                        }
                    },
                    .onComplete = [this, &session, figs](
                        keel::StringRef query,
                        keel::Array<guikit::AddressBarEntry>& out
                    ) {
                        const keel::StringRef q = trimAsciiFig(query);
                        if (asciiContainsIgnoreCaseFig("Figures", q)) {
                            out.push_back(guikit::AddressBarEntry{
                                .text = keel::String::from("Figures"),
                                .value = keel::String::from("Figures"),
                                .suffix = keel::format("{} open", figs.size()),
                                .active = m_overviewActive
                            });
                        }

                        // Detect numeric prefix like "1/" so typing "1/" suggests Figure 1's subplots immediately
                        keel::i32 prefix_fig_id = -1;
                        keel::StringRef sub_filter{};
                        for (keel::usize s = 0u; s < q.size(); ++s) {
                            if (q[s] == '/' || q[s] == '>') {
                                prefix_fig_id = matchFigureInList(figs, q.substr(0u, s));
                                sub_filter = trimAsciiFig(q.substr(s + 1u));
                                break;
                            }
                        }

                        const keel::i32 gcf_id = session.currentFigureId();
                        for (keel::usize i = 0u; i < figs.size(); ++i) {
                            const WireFigureSummary& f = figs[i];
                            const FigureViewResponse* fdata = figureDataForId(f.node_id);

                            if (prefix_fig_id <= 0 &&
                                (q.empty() ||
                                 asciiContainsIgnoreCaseFig(f.display_title.as_ref(), q) ||
                                 (!f.name.empty() && asciiContainsIgnoreCaseFig(f.name.as_ref(), q)))) {
                                out.push_back(guikit::AddressBarEntry{
                                    .text = f.display_title.clone(),
                                    .value = f.display_title.clone(),
                                    .tabValue = (fdata != nullptr && fdata->axes.size() > 1u)
                                        ? keel::format("{} / ", f.display_title)
                                        : f.display_title.clone(),
                                    .suffix = (f.node_id == gcf_id) ? keel::String::from("gcf") : keel::String{},
                                    .active = (!m_overviewActive && m_focusedAxesId < 0 && f.node_id == m_targetFigId)
                                });
                            }

                            if (fdata != nullptr && fdata->axes.size() > 1u) {
                                if (prefix_fig_id > 0 && prefix_fig_id != f.node_id) {
                                    continue;
                                }
                                keel::Array<keel::usize> order;
                                collectVisualSubplotOrderView(fdata->axes.as_ref(), order);
                                for (keel::usize k = 0u; k < order.size(); ++k) {
                                    const WireAxesData& ax = fdata->axes[order[k]];
                                    const keel::String sub_lbl = formatSubplotSegmentLabel(k, ax);
                                    const keel::String full_lbl = keel::format("{} / {}", f.display_title, sub_lbl);
                                    const bool matches = (prefix_fig_id == f.node_id)
                                        ? (sub_filter.empty() || asciiContainsIgnoreCaseFig(sub_lbl.as_ref(), sub_filter))
                                        : (q.empty() || asciiContainsIgnoreCaseFig(full_lbl.as_ref(), q));
                                    if (matches) {
                                        out.push_back(guikit::AddressBarEntry{
                                            .text = full_lbl.clone(),
                                            .value = full_lbl.clone(),
                                            .suffix = ax.is_3d
                                                ? keel::String::from("3D")
                                                : (ax.polar ? keel::String::from("polar") : keel::String{}),
                                            .active = (!m_overviewActive && f.node_id == m_targetFigId && m_focusedAxesId == ax.node_id)
                                        });
                                    }
                                }
                            }
                        }
                    }
                },
                {
                    .placeholder = "Figure or subplot (e.g. Figures, 1, 1/2, Figure 1 / Subplot 2)...",
                    .editable = true,
                    .showTrailingSeparator = last_has_children,
                    .completionRevision = m_completeRevision,
                    .size = guikit::UiSize::Sm,
                    .width = guikit::SizeMode::Stretch
                }
            );

            if (bar.clickedSegment.has_value()) {
                const keel::usize idx = *bar.clickedSegment;
                if (root_offset > 0u && idx == 0u) {
                    if (!m_overviewActive) {
                        openOverview();
                    }
                } else if (idx == root_offset) {
                    if (cur_subplot_focused) {
                        clearFocusedSubplot();
                    }
                }
            } else if (bar.childSegment.has_value() && !bar.selectedChildValue.empty()) {
                const keel::StringRef val = bar.selectedChildValue;
                if (val.starts_with("fig:")) {
                    keel::i32 fid = 0;
                    if (parsePositiveIntFig(val.substr(4u), fid) && fid > 0) {
                        openFigure(fid, -1);
                        requestViewRefresh(session, false);
                    }
                } else if (val == "ax:all") {
                    clearFocusedSubplot();
                } else if (val.starts_with("ax:")) {
                    keel::i32 aid = 0;
                    if (parsePositiveIntFig(val.substr(3u), aid) && aid > 0) {
                        focusSubplot(aid);
                    }
                }
            } else if (bar.selectedHistory.has_value() && *bar.selectedHistory < m_recentPaths.size()) {
                const keel::String chosen = m_recentPaths[*bar.selectedHistory].clone();
                keel::discard(navigateAddress(session, chosen.as_ref()));
            } else if (bar.submittedText) {
                const keel::String submitted = m_addressInput.clone();
                if (navigateAddress(session, submitted.as_ref())) {
                    m_addressInput.clear();
                } else {
                    m_addressInput = canonical_addr.clone();
                }
            } else if (!bar.isEditing && m_addressInput != canonical_addr) {
                m_addressInput = canonical_addr.clone();
            }

            if (!session.isConnected()) {
                keel::discard(guikit::Tag(ui, "Engine disconnected", {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                }));
                if (opts.on_restart_engine) {
                    if (guikit::Button(ui, {
                        .text = "Restart Engine",
                        .icon = guikit::Icon::Refresh(),
                        .tooltip = "Restart the NumKit engine process",
                        .size = guikit::UiSize::Sm,
                        .style = guikit::ButtonStyle::Soft,
                        .variant = guikit::UiVariant::Primary
                    })) {
                        opts.on_restart_engine();
                    }
                }
            }

            if (!opts.show_title_bar && opts.show_popout_button && m_overviewActive) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ExternalLink(),
                    .square = true,
                    .tooltip = "Open Figures in separate window",
                    .disabled = !session.isConnected(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    dispatchPopout(-1, -1, true);
                }
            }
        }

        // ── 3A. Root `Figures` Live Gallery Overview ─────────────────────────
        if (m_overviewActive) {
            if (m_targetFigId > 0) {
                m_gallery.setSelectedFigureId(m_targetFigId);
            }
            m_gallery.render(
                ui,
                session,
                /*compact_layout=*/false,
                FiguresGalleryCallbacks{
                    .on_open_figure = [this, &session](keel::i32 fid) {
                        openFigure(fid, -1);
                        requestViewRefresh(session, false);
                    },
                    .on_open_subplot = [this, &session](keel::i32 fid, keel::i32 aid) {
                        openFigure(fid, aid);
                        requestViewRefresh(session, false);
                    },
                    .on_open_window = [&opts, &dispatchPopout](keel::i32 fid) {
                        if (opts.on_open_figure_in_window) {
                            opts.on_open_figure_in_window(fid);
                        } else {
                            dispatchPopout(fid, -1, false);
                        }
                    }
                },
                opts.window_metrics_text
            );
            return;
        }

        const WireAxesData* active_wire_ax = findWireAxes(m_activeAxesId);
        const AxesInteractiveState* active_st = findAxesState(m_activeAxesId);
        const bool can_back = (active_st != nullptr) && (active_st->history_pos > 0u);
        const bool can_fwd = (active_st != nullptr) && (active_st->history_pos + 1u < active_st->history.size());

        // ── 3B. Scientific Figure Toolbar ────────────────────────────────────
        const guikit::Border tb_border{.width = 1.0f, .radius = 0.0f};

        FigureToolbarCallbacks tcb{};
        tcb.on_new_figure = [&session]() {
            keel::discard(session.eval("figure;", true));
            keel::discard(session.requestFigureList());
        };
        tcb.on_show_all_subplots = [this]() {
            clearFocusedSubplot();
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
            FiguresView* self = this;
            EngineSession* sp = &session;
            keel::discard(session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            }));
        };
        tcb.on_toggle_legend = [this, &session]() {
            if (m_activeAxesId < 0) return;
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::ToggleLegend;
            ireq.fig_node_id = m_targetFigId;
            ireq.axes_node_id = m_activeAxesId;
            keel::Arc<bool> alive = m_alive;
            FiguresView* self = this;
            EngineSession* sp = &session;
            keel::discard(session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            }));
        };
        tcb.on_toggle_colorbar = [this, &session]() {
            if (m_activeAxesId < 0) return;
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::ToggleColorbar;
            ireq.fig_node_id = m_targetFigId;
            ireq.axes_node_id = m_activeAxesId;
            keel::Arc<bool> alive = m_alive;
            FiguresView* self = this;
            EngineSession* sp = &session;
            keel::discard(session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            }));
        };
        tcb.on_select_colormap = [this, &session](keel::StringRef cmap) {
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::SetColormap;
            ireq.fig_node_id = m_targetFigId;
            ireq.axes_node_id = m_activeAxesId;
            ireq.str_param = keel::String::from(cmap);
            keel::Arc<bool> alive = m_alive;
            FiguresView* self = this;
            EngineSession* sp = &session;
            keel::discard(session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            }));
        };
        tcb.on_clear_figure = [this, &session]() {
            if (m_targetFigId < 0) return;
            m_pinnedTips.clear();
            m_hasHoverTip = false;
            m_focusedAxesId = -1;
            FigureInteractRequest ireq;
            ireq.kind = FigureInteractKind::ClearFigure;
            ireq.fig_node_id = m_targetFigId;
            keel::Arc<bool> alive = m_alive;
            FiguresView* self = this;
            EngineSession* sp = &session;
            keel::discard(session.figureInteract(ireq, [alive, self, sp](keel::u32, FigureInteractResponse) {
                if (*alive) self->requestViewRefresh(*sp, false);
            }));
        };
        tcb.on_export = [this, &ui, &session](FigureExportFormat fmt) {
            triggerSaveExportDialog(ui, session, fmt);
        };
        tcb.on_popout = [this, &dispatchPopout, effective_focused_axes_id]() {
            dispatchPopout(m_targetFigId, effective_focused_axes_id, false);
        };

        FigureToolbar::render(
            ui,
            session,
            m_targetFigId,
            active_wire_ax,
            m_tool,
            can_back,
            can_fwd,
            cur_subplot_focused,
            !opts.show_title_bar && opts.show_popout_button,
            tb_border,
            tcb
        );

        // ── 4. Main Figure Canvas (Retained Base Layer + 0ms Overlays) ──────
        if (!m_hasData || (m_figData.axes.empty() && m_figData.annotations.empty())) {
            if (auto empty = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .gap = 8.0f,
                .padding = guikit::Padding::All(24.0f),
                .align = guikit::Alignment::Center,
                .justify = guikit::Justify::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.surface}
            })) {
                guikit::Text(
                    ui,
                    !session.isConnected()
                        ? "Not connected to a numkit engine session."
                        : (!m_hasData ? "Loading figure..." : "Empty figure. Run plot(...) to add axes."),
                    {.role = guikit::TextRole::BodySmall, .variant = guikit::UiVariant::Muted}
                );
            }
            if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
                if (!session.isConnected()) {
                    sb.Segment({
                        .text = "Disconnected",
                        .dotColor = ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger),
                        .priority = 10
                    });
                } else {
                    sb.Segment({.text = !m_hasData ? "Loading..." : "Empty figure", .priority = 10});
                }
                sb.Spacer();
                if (!opts.window_metrics_text.empty()) {
                    sb.Segment({.text = opts.window_metrics_text, .priority = -1});
                }
            }
            return;
        }

        // Compute base-layer hash & total visual hash (including live overlays)
        const guikit::Color theme_accent = ui.GetTheme().palette.accent;
        keel::Hasher hasher;
        hasher.add(
            m_syncedSceneGen,
            m_targetFigId,
            m_activeAxesId,
            effective_focused_axes_id,
            theme_accent.r,
            theme_accent.g,
            theme_accent.b
        );
        for (keel::usize i = 0u; i < m_axesStates.size(); ++i) {
            const AxesInteractiveState& s = m_axesStates[i];
            hasher.add(s.x_lo, s.x_hi, s.y_lo, s.y_hi, s.y2_lo, s.y2_hi,
                       s.r_lo, s.r_hi, s.view_az, s.view_el);
        }
        const keel::u64 base_hash = keel::hash_u64(hasher.finish());

        hasher.add(m_dragMode, m_dragCurMouse.x, m_dragCurMouse.y, m_pinnedTips.size());
        if (m_hasHoverTip) {
            hasher.add(m_hoverTip.point_index + 1ULL);
        }
        const keel::u64 total_hash = keel::hash_u64(hasher.finish());

        FiguresView* self = this;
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
            [self, base_hash, effective_focused_axes_id](
                guikit::ICanvas& canvas,
                guikit::Rect bounds,
                const guikit::Response&,
                const guikit::UiTheme& theme
            ) {
                const guikit::Color fig_bg = toGuiColor(self->m_figData.bg_color);
                const guikit::Color active_accent = theme.EnsureReadableAccent(theme.palette.accent, fig_bg, 3.0f);
                AxesLayout::computeFigureLayout(
                    self->m_figData,
                    self->m_axesStates.as_ref(),
                    bounds,
                    &canvas,
                    self->m_superTitleRect,
                    self->m_layoutBoxes,
                    effective_focused_axes_id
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
                        keel::discard(self->findOrCreateAxesState(self->m_figData.axes[i]));
                    }
                    drawBaseFigureScene(
                        canvas,
                        bounds,
                        self->m_figData,
                        self->m_axesStates.as_ref(),
                        self->m_layoutBoxes.as_ref(),
                        self->m_superTitleRect,
                        self->m_activeAxesId,
                        effective_focused_axes_id,
                        active_accent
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
                            active_accent.WithAlpha(42u),
                            active_accent.WithAlpha(230u),
                            1.25f
                        );
                    }
                }

                auto drawTipFor = [&](const FigureDataTip& tip, bool pinned) {
                    for (keel::usize i = 0u; i < self->m_figData.axes.size() && i < self->m_layoutBoxes.size(); ++i) {
                        if (self->m_figData.axes[i].node_id == tip.axes_node_id &&
                            self->m_layoutBoxes[i].plot_rect.w >= 2.0f &&
                            self->m_layoutBoxes[i].plot_rect.h >= 2.0f) {
                            if (const AxesInteractiveState* st = self->findAxesState(tip.axes_node_id)) {
                                drawDataTipCallout(canvas, theme, tip, self->m_figData.axes[i], *st, self->m_layoutBoxes[i], bounds, pinned);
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

        // Ensure layout boxes are exact for current subplot focus state even before paint callback runs
        bool layout_focus_mismatch = (m_layoutBoxes.size() != m_figData.axes.size());
        if (!layout_focus_mismatch && m_figData.axes.size() > 1u) {
            for (keel::usize i = 0u; i < m_layoutBoxes.size(); ++i) {
                const bool should_be_visible = (effective_focused_axes_id < 0) ||
                                               (m_layoutBoxes[i].axes_node_id == effective_focused_axes_id);
                const bool is_visible = (m_layoutBoxes[i].plot_rect.w >= 2.0f && m_layoutBoxes[i].plot_rect.h >= 2.0f);
                if (should_be_visible != is_visible) {
                    layout_focus_mismatch = true;
                    break;
                }
            }
        }
        if (layout_focus_mismatch && cres.rect.w > 16.0f && cres.rect.h > 16.0f) {
            AxesLayout::computeFigureLayout(
                m_figData,
                m_axesStates.as_ref(),
                cres.rect,
                ui.GetCanvas(),
                m_superTitleRect,
                m_layoutBoxes,
                effective_focused_axes_id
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
                if (pr.w < 2.0f || pr.h < 2.0f) {
                    continue;
                }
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

        if (cres.hovered && ui.IsMouseClicked(guikit::MouseButton::Right) && hit_idx != keel::kInvalidIndex) {
            m_activeAxesId = m_figData.axes[hit_idx].node_id;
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
                    FiguresView* self_ptr = this;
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
                            FiguresView* self_ptr = this;
                            EngineSession* sp = &session;
                            keel::discard(session.figureInteract(ireq, [alive, self_ptr, sp](keel::u32, FigureInteractResponse) {
                                if (*alive) self_ptr->requestViewRefresh(*sp, false);
                            }));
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
                            FiguresView* self_ptr = this;
                            const keel::i32 target_ax_id = ax.node_id;
                            keel::discard(session.figureHitTest(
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
                            ));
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
            if (m_figData.axes.size() > 1u) {
                if (cur_subplot_focused) {
                    if (cmenu.Item("Show All Subplots", {.icon = guikit::Icon::Collapse()})) {
                        clearFocusedSubplot();
                    }
                } else {
                    if (cmenu.Item("Focus Subplot", {
                        .icon = guikit::Icon::Expand(),
                        .disabled = (m_activeAxesId < 0)
                    })) {
                        focusSubplot(m_activeAxesId);
                    }
                }
                if (auto sub_menu = cmenu.SubMenu("Open Subplot", {.icon = guikit::Icon::LineChart()})) {
                    for (keel::usize k = 0u; k < visual_axes_order.size(); ++k) {
                        const WireAxesData& ax = m_figData.axes[visual_axes_order[k]];
                        const keel::String lbl = formatSubplotSegmentLabel(k, ax);
                        if (sub_menu.Item(lbl.as_ref(), {
                            .icon = (cur_subplot_focused && ax.node_id == m_focusedAxesId) ? guikit::Icon::Check() : guikit::Icon{}
                        })) {
                            focusSubplot(ax.node_id);
                        }
                    }
                }
                cmenu.Separator();
            }
            if (cmenu.Item("Figures Overview", {.icon = guikit::Icon::ArrowUp()})) {
                openOverview();
            }
            cmenu.Separator();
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

        // ── 5. Bottom Live Coordinates & LOD StatusBar ──────────────────────
        if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
            if (!session.isConnected()) {
                sb.Segment({
                    .text = "Disconnected",
                    .dotColor = ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger),
                    .priority = 10
                });
            } else if (m_hasHoverReadout) {
                const WireAxesData* hax = findWireAxes(m_hoverAxesId);
                const bool is_polar_hover = (hax != nullptr) && hax->polar;
                sb.Segment({
                    .text = is_polar_hover
                        ? ui.Format("Theta: {:.1f}°   R: {}", m_hoverDataX, TickEngine::formatValueCompact(m_hoverDataY))
                        : ui.Format("X: {}   Y: {}",
                                    TickEngine::formatValueCompact(m_hoverDataX),
                                    TickEngine::formatValueCompact(m_hoverDataY)),
                    .priority = 10
                });
            } else if (active_wire_ax != nullptr && active_wire_ax->is_3d && active_st != nullptr) {
                sb.Segment({
                    .text = ui.Format("Az: {:.1f}°   El: {:.1f}°", active_st->view_az, active_st->view_el),
                    .priority = 10
                });
            } else {
                sb.Segment({
                    .text = "Ready",
                    .dotColor = ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Success),
                    .priority = 10
                });
            }

            if (cur_subplot_focused && !visual_axes_order.empty()) {
                sb.Separator();
                sb.Segment({
                    .text = ui.Format("Subplot {} of {}", focused_visual_idx + 1u, visual_axes_order.size()),
                    .priority = 8
                });
            } else if (visual_axes_order.size() > 1u) {
                sb.Separator();
                sb.Segment({
                    .text = ui.Format("{} subplots", visual_axes_order.size()),
                    .priority = 5
                });
            }

            // Compute raw point count & decimation summary across displayed axes
            keel::u64 total_pts = 0u;
            keel::usize render_pts = 0u;
            bool any_decimated = false;
            for (keel::usize a = 0u; a < m_figData.axes.size(); ++a) {
                if (effective_focused_axes_id >= 0 && m_figData.axes[a].node_id != effective_focused_axes_id) {
                    continue;
                }
                for (keel::usize s = 0u; s < m_figData.axes[a].series.size(); ++s) {
                    const WireSeriesData& sd = m_figData.axes[a].series[s];
                    total_pts += sd.raw_point_count;
                    render_pts += sd.x.size();
                    any_decimated = any_decimated || sd.decimated;
                }
            }

            if (!m_statusBanner.empty()) {
                sb.Separator();
                sb.Segment({
                    .text = m_statusBanner.as_ref(),
                    .priority = 9
                });
            } else if (total_pts > 0u) {
                sb.Separator();
                sb.Segment({
                    .text = any_decimated
                        ? ui.Format("{} pts → {} LOD", total_pts, render_pts)
                        : ui.Format("{} {}", total_pts, total_pts == 1u ? "pt" : "pts"),
                    .priority = 7
                });
            }

            sb.Spacer();
            if (!opts.window_metrics_text.empty()) {
                sb.Segment({.text = opts.window_metrics_text, .priority = -1});
            }
        }
    }
}

void FiguresView::renderPreview(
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
