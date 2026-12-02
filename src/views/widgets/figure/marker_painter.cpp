#include <numkit/ide/views/widgets/figure/marker_painter.hpp>

#include <keel/math.h>

namespace numkit::ide {

void MarkerPainter::drawStyledSegment(
    guikit::ICanvas& canvas,
    guikit::Vec2 p0,
    guikit::Vec2 p1,
    WireLineStyle style,
    guikit::Color color,
    keel::f32 width_px
) {
    if (style == WireLineStyle::None || color.a == 0u || width_px <= 0.0f) {
        return;
    }
    if (style == WireLineStyle::Solid) {
        canvas.DrawLine(p0, p1, color, width_px);
        return;
    }

    const keel::f32 dx = p1.x - p0.x;
    const keel::f32 dy = p1.y - p0.y;
    const keel::f32 len = keel::sqrt(dx * dx + dy * dy);
    if (len < 0.5f) {
        return;
    }
    const keel::f32 ux = dx / len;
    const keel::f32 uy = dy / len;

    if (style == WireLineStyle::Dashed || style == WireLineStyle::Dotted) {
        const keel::f32 on_px = (style == WireLineStyle::Dashed)
            ? keel::max(5.0f, width_px * 4.5f)
            : keel::max(1.8f, width_px * 1.4f);
        const keel::f32 off_px = (style == WireLineStyle::Dashed)
            ? keel::max(3.5f, width_px * 3.0f)
            : keel::max(2.8f, width_px * 2.2f);
        keel::f32 d = 0.0f;
        while (d < len) {
            const keel::f32 d1 = keel::min(len, d + on_px);
            canvas.DrawLine(
                guikit::Vec2(p0.x + ux * d, p0.y + uy * d),
                guikit::Vec2(p0.x + ux * d1, p0.y + uy * d1),
                color,
                width_px
            );
            d += on_px + off_px;
        }
        return;
    }

    // Dash-Dot ('-.')
    const keel::f32 dash_px = keel::max(6.0f, width_px * 5.0f);
    const keel::f32 gap_px = keel::max(2.5f, width_px * 2.2f);
    const keel::f32 dot_px = keel::max(1.8f, width_px * 1.4f);
    keel::f32 d = 0.0f;
    bool dash_phase = true;
    while (d < len) {
        const keel::f32 seg = dash_phase ? dash_px : dot_px;
        const keel::f32 d1 = keel::min(len, d + seg);
        canvas.DrawLine(
            guikit::Vec2(p0.x + ux * d, p0.y + uy * d),
            guikit::Vec2(p0.x + ux * d1, p0.y + uy * d1),
            color,
            width_px
        );
        d += seg + gap_px;
        dash_phase = !dash_phase;
    }
}

void MarkerPainter::drawStyledPolyline(
    guikit::ICanvas& canvas,
    keel::ArrayRef<guikit::Vec2> pts,
    WireLineStyle style,
    guikit::Color color,
    keel::f32 width_px
) {
    if (pts.size() < 2u || style == WireLineStyle::None || color.a == 0u) {
        return;
    }
    if (style == WireLineStyle::Solid) {
        guikit::VectorPath path;
        path.Reserve(pts.size(), pts.size());
        path.MoveTo(pts[0u]);
        for (keel::usize i = 1u; i < pts.size(); ++i) {
            path.LineTo(pts[i]);
        }
        guikit::PathPaint paint{};
        paint.strokeColor = color;
        paint.strokeWidthPx = width_px;
        paint.renderStroke = true;
        canvas.DrawPath(path, paint);
        return;
    }

    for (keel::usize i = 0u; i + 1u < pts.size(); ++i) {
        drawStyledSegment(canvas, pts[i], pts[i + 1u], style, color, width_px);
    }
}

void MarkerPainter::drawMarker(
    guikit::ICanvas& canvas,
    guikit::Vec2 c,
    keel::StringRef marker,
    keel::f32 r,
    guikit::Color edge_color,
    bool draw_edge,
    guikit::Color face_color,
    bool draw_face,
    keel::f32 stroke_px
) {
    if (marker.empty() || r <= 0.2f) return;
    const char m = marker[0u];
    const guikit::Color stroke = draw_edge ? edge_color : guikit::Color(0u, 0u, 0u, 0u);
    const guikit::Color fill = draw_face ? face_color : guikit::Color(0u, 0u, 0u, 0u);
    const keel::f32 sw = draw_edge ? stroke_px : 0.0f;

    switch (m) {
    case '.': {
        const keel::f32 dr = keel::max(1.6f, r * 0.55f);
        const guikit::Color dc = draw_edge ? edge_color : face_color;
        canvas.DrawRoundRect(guikit::Rect(c.x - dr, c.y - dr, dr * 2.0f, dr * 2.0f), dr, dc);
        break;
    }
    case 'o': {
        canvas.DrawRoundRect(guikit::Rect(c.x - r, c.y - r, r * 2.0f, r * 2.0f), r, fill, stroke, sw);
        break;
    }
    case 's': {
        canvas.DrawRoundRect(guikit::Rect(c.x - r, c.y - r, r * 2.0f, r * 2.0f), 0.0f, fill, stroke, sw);
        break;
    }
    case '+': {
        const guikit::Color lc = draw_edge ? edge_color : face_color;
        canvas.DrawLine(guikit::Vec2(c.x - r, c.y), guikit::Vec2(c.x + r, c.y), lc, keel::max(1.0f, stroke_px));
        canvas.DrawLine(guikit::Vec2(c.x, c.y - r), guikit::Vec2(c.x, c.y + r), lc, keel::max(1.0f, stroke_px));
        break;
    }
    case 'x': {
        const keel::f32 d = r * 0.75f;
        const guikit::Color lc = draw_edge ? edge_color : face_color;
        canvas.DrawLine(guikit::Vec2(c.x - d, c.y - d), guikit::Vec2(c.x + d, c.y + d), lc, keel::max(1.0f, stroke_px));
        canvas.DrawLine(guikit::Vec2(c.x - d, c.y + d), guikit::Vec2(c.x + d, c.y - d), lc, keel::max(1.0f, stroke_px));
        break;
    }
    case '*': {
        const keel::f32 d = r * 0.72f;
        const guikit::Color lc = draw_edge ? edge_color : face_color;
        const keel::f32 lw = keel::max(1.0f, stroke_px);
        canvas.DrawLine(guikit::Vec2(c.x - r, c.y), guikit::Vec2(c.x + r, c.y), lc, lw);
        canvas.DrawLine(guikit::Vec2(c.x, c.y - r), guikit::Vec2(c.x, c.y + r), lc, lw);
        canvas.DrawLine(guikit::Vec2(c.x - d, c.y - d), guikit::Vec2(c.x + d, c.y + d), lc, lw);
        canvas.DrawLine(guikit::Vec2(c.x - d, c.y + d), guikit::Vec2(c.x + d, c.y - d), lc, lw);
        break;
    }
    case 'd': {
        guikit::VectorPath p;
        p.MoveTo(guikit::Vec2(c.x, c.y - r * 1.15f));
        p.LineTo(guikit::Vec2(c.x + r * 0.9f, c.y));
        p.LineTo(guikit::Vec2(c.x, c.y + r * 1.15f));
        p.LineTo(guikit::Vec2(c.x - r * 0.9f, c.y));
        p.Close();
        guikit::PathPaint paint{};
        paint.fillColor = fill;
        paint.strokeColor = stroke;
        paint.strokeWidthPx = sw;
        paint.renderFill = draw_face;
        paint.renderStroke = draw_edge;
        canvas.DrawPath(p, paint);
        break;
    }
    case '^': {
        canvas.DrawTriangle(
            guikit::Vec2(c.x, c.y - r),
            guikit::Vec2(c.x + r * 0.95f, c.y + r * 0.8f),
            guikit::Vec2(c.x - r * 0.95f, c.y + r * 0.8f),
            fill, stroke, sw
        );
        break;
    }
    case 'v': {
        canvas.DrawTriangle(
            guikit::Vec2(c.x, c.y + r),
            guikit::Vec2(c.x - r * 0.95f, c.y - r * 0.8f),
            guikit::Vec2(c.x + r * 0.95f, c.y - r * 0.8f),
            fill, stroke, sw
        );
        break;
    }
    case '<': {
        canvas.DrawTriangle(
            guikit::Vec2(c.x - r, c.y),
            guikit::Vec2(c.x + r * 0.8f, c.y - r * 0.95f),
            guikit::Vec2(c.x + r * 0.8f, c.y + r * 0.95f),
            fill, stroke, sw
        );
        break;
    }
    case '>': {
        canvas.DrawTriangle(
            guikit::Vec2(c.x + r, c.y),
            guikit::Vec2(c.x - r * 0.8f, c.y + r * 0.95f),
            guikit::Vec2(c.x - r * 0.8f, c.y - r * 0.95f),
            fill, stroke, sw
        );
        break;
    }
    case 'p':
    case 'h': {
        const keel::usize n_pts = (m == 'p') ? 10u : 12u;
        guikit::VectorPath p;
        constexpr keel::f32 kPi = 3.14159265f;
        for (keel::usize k = 0u; k < n_pts; ++k) {
            const keel::f32 rad = ((k % 2u) == 0u) ? (r * 1.15f) : (r * 0.5f);
            const keel::f32 ang = -0.5f * kPi + (2.0f * kPi * keel::as<keel::f32>(k)) / keel::as<keel::f32>(n_pts);
            const guikit::Vec2 pt(c.x + rad * keel::cos(ang), c.y + rad * keel::sin(ang));
            if (k == 0u) p.MoveTo(pt);
            else p.LineTo(pt);
        }
        p.Close();
        guikit::PathPaint paint{};
        paint.fillColor = fill;
        paint.strokeColor = stroke;
        paint.strokeWidthPx = sw;
        paint.renderFill = draw_face;
        paint.renderStroke = draw_edge;
        canvas.DrawPath(p, paint);
        break;
    }
    default:
        canvas.DrawRoundRect(guikit::Rect(c.x - r, c.y - r, r * 2.0f, r * 2.0f), r, fill, stroke, sw);
        break;
    }
}

} // namespace numkit::ide
