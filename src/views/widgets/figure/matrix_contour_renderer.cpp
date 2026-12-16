#include <numkit/ide/views/widgets/figure/matrix_contour_renderer.hpp>

#include <keel/math.h>
#include <keel/number.h>
#include <keel/static_array.h>
#include <numkit/ide/views/widgets/figure/marker_painter.hpp>
#include <numkit/ide/views/widgets/figure/tick_engine.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::u32 packAbgr(keel::u8 r, keel::u8 g, keel::u8 b, keel::u8 a = 255u) noexcept {
    return (keel::as<keel::u32>(a) << 24u) |
           (keel::as<keel::u32>(b) << 16u) |
           (keel::as<keel::u32>(g) << 8u)  |
           keel::as<keel::u32>(r);
}

[[nodiscard]] keel::f64 gridCoordX(const WireSeriesData& s, keel::usize r, keel::usize c, keel::usize cols) noexcept {
    if (s.x.size() >= (r + 1u) * cols) {
        return s.x[r * cols + c];
    }
    if (c < s.x.size()) {
        return s.x[c];
    }
    return keel::as<keel::f64>(c + 1u);
}

[[nodiscard]] keel::f64 gridCoordY(const WireSeriesData& s, keel::usize r, keel::usize c, keel::usize cols) noexcept {
    if (s.y.size() >= (r + 1u) * cols) {
        return s.y[r * cols + c];
    }
    if (r < s.y.size()) {
        return s.y[r];
    }
    return keel::as<keel::f64>(r + 1u);
}

struct ValVertex {
    keel::f32 sx = 0.0f;
    keel::f32 sy = 0.0f;
    keel::f64 val = 0.0;
};

// Clips polygon `in_pts[0..in_n-1]` against `val >= thresh` (if `keep_ge`) or `val <= thresh` (if `!keep_ge`).
[[nodiscard]] keel::usize clipValPoly(
    const ValVertex* in_pts,
    keel::usize in_n,
    keel::f64 thresh,
    bool keep_ge,
    ValVertex* out_pts
) noexcept {
    if (in_n == 0u) return 0u;
    auto inside = [&](const ValVertex& v) noexcept -> bool {
        return keep_ge ? (v.val >= thresh) : (v.val <= thresh);
    };
    keel::usize out_n = 0u;
    ValVertex prev = in_pts[in_n - 1u];
    bool prev_in = inside(prev);
    for (keel::usize i = 0u; i < in_n; ++i) {
        const ValVertex cur = in_pts[i];
        const bool cur_in = inside(cur);
        if (cur_in != prev_in) {
            const keel::f64 dv = cur.val - prev.val;
            const keel::f32 t = (keel::abs(dv) > 1e-15)
                ? keel::as<keel::f32>(keel::clamp((thresh - prev.val) / dv, 0.0, 1.0))
                : 0.5f;
            out_pts[out_n++] = ValVertex{
                prev.sx + (cur.sx - prev.sx) * t,
                prev.sy + (cur.sy - prev.sy) * t,
                thresh
            };
        }
        if (cur_in) {
            out_pts[out_n++] = cur;
        }
        prev = cur;
        prev_in = cur_in;
    }
    return out_n;
}

void drawImageOrHeatmap(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const WireSeriesData& s,
    guikit::Color fig_bg
) {
    const guikit::Rect pr = box.plot_rect;
    const keel::usize img_r = keel::as<keel::usize>(s.image_rows);
    const keel::usize img_c = keel::as<keel::usize>(s.image_cols);
    if (img_r == 0u || img_c == 0u || s.image_pixels.empty()) return;

    const bool ry = s.right_y_axis && ax.yy_enabled;
    const keel::f64 y_lo = ry ? state.y2_lo : state.y_lo;
    const keel::f64 y_hi = ry ? state.y2_hi : state.y_hi;
    const bool y_log = ry ? ax.y2_log : ax.y_log;

    // Determine data-space pixel center bounds
    keel::f64 x_first = 1.0;
    keel::f64 x_last = keel::as<keel::f64>(img_c);
    if (!s.x.empty()) {
        x_first = s.x[0u];
        x_last = (s.x.size() >= 2u) ? s.x[s.x.size() - 1u] : x_first;
    }
    keel::f64 y_first = 1.0;
    keel::f64 y_last = keel::as<keel::f64>(img_r);
    if (!s.y.empty()) {
        y_first = s.y[0u];
        y_last = (s.y.size() >= 2u) ? s.y[s.y.size() - 1u] : y_first;
    }

    const keel::f64 hx = (img_c > 1u) ? (0.5 * (x_last - x_first) / keel::as<keel::f64>(img_c - 1u)) : 0.5;
    const keel::f64 hy = (img_r > 1u) ? (0.5 * (y_last - y_first) / keel::as<keel::f64>(img_r - 1u)) : 0.5;

    const keel::f32 sx0 = TickEngine::dataToScreenX(x_first - hx, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
    const keel::f32 sx1 = TickEngine::dataToScreenX(x_last + hx, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
    const keel::f32 sy0 = TickEngine::dataToScreenY(y_first - hy, y_lo, y_hi, y_log, ax.y_reverse, pr);
    const keel::f32 sy1 = TickEngine::dataToScreenY(y_last + hy, y_lo, y_hi, y_log, ax.y_reverse, pr);
    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) {
        return;
    }

    const bool flip_x = (sx1 < sx0);
    // Row 0 of `image_pixels` corresponds to `y_first - hy`; if `sy0 > sy1` (normal YDir='normal' where Y increases upward),
    // row 0 is at the bottom of `dest_rect` so we flip rows vertically into screen top-to-bottom order!
    const bool flip_y = (sy0 > sy1);

    const guikit::Rect dest_rect(
        keel::min(sx0, sx1),
        keel::min(sy0, sy1),
        keel::max(1.0f, keel::abs(sx1 - sx0)),
        keel::max(1.0f, keel::abs(sy1 - sy0))
    );

    const keel::u8 opacity = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    if (opacity == 0u) return;

    keel::Array<keel::u32> abgr;
    abgr.resize(img_r * img_c, 0u);

    if (s.kind == WireChartKind::ImageRgb) {
        if (s.image_pixels.size() < img_r * img_c * 4u) return;
        for (keel::usize dr = 0u; dr < img_r; ++dr) {
            const keel::usize sr = flip_y ? (img_r - 1u - dr) : dr;
            for (keel::usize dc = 0u; dc < img_c; ++dc) {
                const keel::usize sc = flip_x ? (img_c - 1u - dc) : dc;
                const keel::usize base = (sr * img_c + sc) * 4u;
                abgr[dr * img_c + dc] = packAbgr(
                    s.image_pixels[base + 0u],
                    s.image_pixels[base + 1u],
                    s.image_pixels[base + 2u],
                    s.image_pixels[base + 3u]
                );
            }
        }
    } else {
        if (s.image_pixels.size() < img_r * img_c) return;
        for (keel::usize dr = 0u; dr < img_r; ++dr) {
            const keel::usize sr = flip_y ? (img_r - 1u - dr) : dr;
            for (keel::usize dc = 0u; dc < img_c; ++dc) {
                const keel::usize sc = flip_x ? (img_c - 1u - dc) : dc;
                const keel::u8 idx = s.image_pixels[sr * img_c + sc];
                if (idx == 255u) {
                    // NaN / missing cell
                    abgr[dr * img_c + dc] = packAbgr(240u, 240u, 240u, 0u);
                } else if (!ax.colormap_lut.empty()) {
                    const keel::usize li = keel::min<keel::usize>(
                        ax.colormap_lut.size() - 1u,
                        (keel::as<keel::usize>(idx) * (ax.colormap_lut.size() - 1u)) / 254u
                    );
                    const WireRgb c = ax.colormap_lut[li];
                    abgr[dr * img_c + dc] = packAbgr(c.r, c.g, c.b, 255u);
                } else {
                    abgr[dr * img_c + dc] = packAbgr(idx, idx, idx, 255u);
                }
            }
        }
    }

    const guikit::PixelRef pref(abgr.as_ref(), keel::as<keel::u32>(img_c), keel::as<keel::u32>(img_r));
    keel::discard(canvas.DrawPixels(pref, dest_rect, 0.0f, opacity));

    // Heatmap cell borders + numeric cell value labels
    if (s.kind == WireChartKind::Heatmap) {
        const keel::f32 cw = dest_rect.w / keel::as<keel::f32>(img_c);
        const keel::f32 ch = dest_rect.h / keel::as<keel::f32>(img_r);

        if (cw >= 8.0f && ch >= 8.0f) {
            const guikit::Color grid_c = resolveFigureSubtleStroke(fig_bg, 65u);
            for (keel::usize c = 1u; c < img_c; ++c) {
                const keel::f32 gx = dest_rect.x + keel::as<keel::f32>(c) * cw;
                canvas.DrawLine({gx, dest_rect.y}, {gx, dest_rect.Bottom()}, grid_c, 0.75f);
            }
            for (keel::usize r = 1u; r < img_r; ++r) {
                const keel::f32 gy = dest_rect.y + keel::as<keel::f32>(r) * ch;
                canvas.DrawLine({dest_rect.x, gy}, {dest_rect.Right(), gy}, grid_c, 0.75f);
            }
        }

        if (ax.cell_label_visible && cw >= 28.0f && ch >= 14.0f && s.z.size() >= img_r * img_c) {
            const keel::f32 fs = keel::clamp(keel::min(ax.font_size, ch * 0.45f), 8.0f, 13.0f);
            char num_buf[32];
            for (keel::usize dr = 0u; dr < img_r; ++dr) {
                const keel::usize sr = flip_y ? (img_r - 1u - dr) : dr;
                const keel::f32 ry_px = dest_rect.y + keel::as<keel::f32>(dr) * ch;
                if (ry_px > pr.Bottom() || ry_px + ch < pr.y) continue;
                for (keel::usize dc = 0u; dc < img_c; ++dc) {
                    const keel::usize sc = flip_x ? (img_c - 1u - dc) : dc;
                    const keel::f32 rx_px = dest_rect.x + keel::as<keel::f32>(dc) * cw;
                    if (rx_px > pr.Right() || rx_px + cw < pr.x) continue;

                    const keel::f64 val = s.z[sr * img_c + sc];
                    keel::StringRef txt = "NaN";
                    if (keel::is_finite(val)) {
                        txt = keel::format_f64_general_to(val, 4, num_buf);
                    }
                    const keel::u32 px = abgr[dr * img_c + dc];
                    const guikit::Color cell_col(
                        keel::as<keel::u8>(px & 0xFFu),
                        keel::as<keel::u8>((px >> 8u) & 0xFFu),
                        keel::as<keel::u8>((px >> 16u) & 0xFFu),
                        255u
                    );
                    const guikit::Color fg = guikit::Color::BestTextColor(
                        cell_col,
                        guikit::Color(22u, 24u, 28u, 255u),
                        guikit::Color(248u, 250u, 252u, 255u)
                    ).WithAlpha(245u);
                    canvas.DrawTextBox(
                        txt,
                        guikit::Rect(rx_px + 2.0f, ry_px, cw - 4.0f, ch),
                        fs,
                        fg,
                        0.5f,
                        0.5f
                    );
                }
            }
        }
    }
}

void drawSurface2D(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const WireSeriesData& s
) {
    const guikit::Rect pr = box.plot_rect;
    const keel::usize rows = keel::as<keel::usize>(s.grid_rows);
    const keel::usize cols = keel::as<keel::usize>(s.grid_cols);
    if (rows < 2u || cols < 2u || s.z.size() < rows * cols) return;

    const bool ry = s.right_y_axis && ax.yy_enabled;
    const keel::f64 y_lo = ry ? state.y2_lo : state.y_lo;
    const keel::f64 y_hi = ry ? state.y2_hi : state.y_hi;
    const bool y_log = ry ? ax.y2_log : ax.y_log;

    const keel::f64 clo = ax.c_lo;
    const keel::f64 chi = (ax.c_hi > ax.c_lo) ? ax.c_hi : (s.c_max > s.c_min ? s.c_max : (clo + 1.0));
    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    const bool draw_fill = (s.face_mode != WireColorMode::None) && (alpha > 0u);
    const bool draw_edge = (s.edge_mode != WireColorMode::None) && (s.line_style != WireLineStyle::None);

    guikit::VectorPath path;
    path.Reserve(6u, 5u);

    for (keel::usize r = 0u; r + 1u < rows; ++r) {
        for (keel::usize c = 0u; c + 1u < cols; ++c) {
            const keel::f64 z00 = s.z[r * cols + c];
            const keel::f64 z01 = s.z[r * cols + (c + 1u)];
            const keel::f64 z11 = s.z[(r + 1u) * cols + (c + 1u)];
            const keel::f64 z10 = s.z[(r + 1u) * cols + c];
            if (!keel::is_finite(z00) || !keel::is_finite(z01) || !keel::is_finite(z11) || !keel::is_finite(z10)) {
                continue;
            }

            const guikit::Vec2 p00{
                TickEngine::dataToScreenX(gridCoordX(s, r, c, cols), state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr),
                TickEngine::dataToScreenY(gridCoordY(s, r, c, cols), y_lo, y_hi, y_log, ax.y_reverse, pr)
            };
            const guikit::Vec2 p01{
                TickEngine::dataToScreenX(gridCoordX(s, r, c + 1u, cols), state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr),
                TickEngine::dataToScreenY(gridCoordY(s, r, c + 1u, cols), y_lo, y_hi, y_log, ax.y_reverse, pr)
            };
            const guikit::Vec2 p11{
                TickEngine::dataToScreenX(gridCoordX(s, r + 1u, c + 1u, cols), state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr),
                TickEngine::dataToScreenY(gridCoordY(s, r + 1u, c + 1u, cols), y_lo, y_hi, y_log, ax.y_reverse, pr)
            };
            const guikit::Vec2 p10{
                TickEngine::dataToScreenX(gridCoordX(s, r + 1u, c, cols), state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr),
                TickEngine::dataToScreenY(gridCoordY(s, r + 1u, c, cols), y_lo, y_hi, y_log, ax.y_reverse, pr)
            };

            const keel::f64 cv = (!s.cdata.empty() && r * cols + c < s.cdata.size())
                ? s.cdata[r * cols + c]
                : (s.face_mode == WireColorMode::Interp ? 0.25 * (z00 + z01 + z11 + z10) : z00);

            guikit::Color fc(0u, 0u, 0u, 0u);
            if (draw_fill) {
                fc = (s.face_mode == WireColorMode::Fixed)
                    ? toGuiColor(s.face_color, alpha)
                    : sampleColormapLut(ax.colormap_lut.as_ref(), cv, clo, chi, alpha);
            }
            guikit::Color ec(0u, 0u, 0u, 0u);
            if (draw_edge) {
                ec = (s.edge_mode == WireColorMode::Fixed)
                    ? toGuiColor(s.edge_color, 210u)
                    : sampleColormapLut(ax.colormap_lut.as_ref(), cv, clo, chi, 235u);
            }

            path.Clear();
            const guikit::Vec2 ring[4] = {p00, p01, p11, p10};
            path.AddClosedRing(keel::ArrayRef<guikit::Vec2>(ring, 4u));
            canvas.DrawPath(path, guikit::PathPaint{
                .fillColor = fc,
                .strokeColor = ec,
                .strokeWidthPx = keel::max(0.5f, s.line_width),
                .renderFill = draw_fill,
                .renderStroke = draw_edge
            });
        }
    }
}

void drawContour2D(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const WireSeriesData& s
) {
    const guikit::Rect pr = box.plot_rect;
    const keel::usize rows = keel::as<keel::usize>(s.grid_rows);
    const keel::usize cols = keel::as<keel::usize>(s.grid_cols);
    if (rows < 2u || cols < 2u || s.z.size() < rows * cols) return;

    const bool ry = s.right_y_axis && ax.yy_enabled;
    const keel::f64 y_lo = ry ? state.y2_lo : state.y_lo;
    const keel::f64 y_hi = ry ? state.y2_hi : state.y_hi;
    const bool y_log = ry ? ax.y2_log : ax.y_log;

    keel::f64 zmin = s.c_min;
    keel::f64 zmax = s.c_max;
    if (!(zmax > zmin)) {
        zmin = ax.c_lo;
        zmax = (ax.c_hi > ax.c_lo) ? ax.c_hi : (zmin + 1.0);
    }

    keel::Array<keel::f64> levels;
    if (!s.aux1.empty()) {
        for (keel::usize i = 0u; i < s.aux1.size(); ++i) {
            if (keel::is_finite(s.aux1[i])) levels.push_back(s.aux1[i]);
        }
    } else {
        constexpr keel::usize kAutoLevels = 9u;
        for (keel::usize i = 1u; i <= kAutoLevels; ++i) {
            levels.push_back(zmin + (zmax - zmin) * keel::as<keel::f64>(i) / keel::as<keel::f64>(kAutoLevels + 1u));
        }
    }
    if (levels.empty()) return;

    const keel::f64 clo = (ax.c_hi > ax.c_lo) ? ax.c_lo : zmin;
    const keel::f64 chi = (ax.c_hi > ax.c_lo) ? ax.c_hi : zmax;
    const keel::u8 fill_alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(0), keel::i64(255))
    );

    // Precompute screen coordinates of grid vertices once
    keel::Array<keel::f32> sxs;
    keel::Array<keel::f32> sys;
    sxs.resize(rows * cols);
    sys.resize(rows * cols);
    for (keel::usize r = 0u; r < rows; ++r) {
        for (keel::usize c = 0u; c < cols; ++c) {
            sxs[r * cols + c] = TickEngine::dataToScreenX(gridCoordX(s, r, c, cols), state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
            sys[r * cols + c] = TickEngine::dataToScreenY(gridCoordY(s, r, c, cols), y_lo, y_hi, y_log, ax.y_reverse, pr);
        }
    }

    // 1. Filled contour bands (`contourf`) via exact half-plane polygon clipping per cell
    if (s.contour_filled && fill_alpha > 0u) {
        keel::Array<keel::f64> band_bounds;
        band_bounds.reserve(levels.size() + 2u);
        band_bounds.push_back(keel::min(zmin, levels[0u]) - 1.0);
        for (keel::usize i = 0u; i < levels.size(); ++i) {
            if (levels[i] > band_bounds[band_bounds.size() - 1u]) {
                band_bounds.push_back(levels[i]);
            }
        }
        const keel::f64 top_bound = keel::max(zmax, band_bounds[band_bounds.size() - 1u]) + 1.0;
        if (top_bound > band_bounds[band_bounds.size() - 1u]) {
            band_bounds.push_back(top_bound);
        }

        guikit::VectorPath poly_path;
        poly_path.Reserve(12u, 10u);
        keel::StaticArray<ValVertex, 12> buf_a{};
        keel::StaticArray<ValVertex, 12> buf_b{};

        for (keel::usize r = 0u; r + 1u < rows; ++r) {
            for (keel::usize c = 0u; c + 1u < cols; ++c) {
                const keel::usize i00 = r * cols + c;
                const keel::usize i01 = r * cols + (c + 1u);
                const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                const keel::usize i10 = (r + 1u) * cols + c;
                const keel::f64 z00 = s.z[i00];
                const keel::f64 z01 = s.z[i01];
                const keel::f64 z11 = s.z[i11];
                const keel::f64 z10 = s.z[i10];
                if (!keel::is_finite(z00) || !keel::is_finite(z01) || !keel::is_finite(z11) || !keel::is_finite(z10)) {
                    continue;
                }
                const keel::f64 cell_min = keel::min(keel::min(z00, z01), keel::min(z11, z10));
                const keel::f64 cell_max = keel::max(keel::max(z00, z01), keel::max(z11, z10));

                const ValVertex quad[4] = {
                    {sxs[i00], sys[i00], z00},
                    {sxs[i01], sys[i01], z01},
                    {sxs[i11], sys[i11], z11},
                    {sxs[i10], sys[i10], z10}
                };

                for (keel::usize b = 0u; b + 1u < band_bounds.size(); ++b) {
                    const keel::f64 blo = band_bounds[b];
                    const keel::f64 bhi = band_bounds[b + 1u];
                    if (cell_max < blo || cell_min > bhi) continue;

                    const keel::f64 rep_c = (b == 0u) ? levels[0u] : blo;
                    const guikit::Color band_col = sampleColormapLut(ax.colormap_lut.as_ref(), rep_c, clo, chi, fill_alpha);

                    keel::usize np = 0u;
                    if (cell_min >= blo && cell_max <= bhi) {
                        for (keel::usize q = 0u; q < 4u; ++q) buf_b[q] = quad[q];
                        np = 4u;
                    } else {
                        const keel::usize n1 = clipValPoly(quad, 4u, blo, true, buf_a.data());
                        np = clipValPoly(buf_a.data(), n1, bhi, false, buf_b.data());
                    }

                    if (np >= 3u) {
                        poly_path.Clear();
                        poly_path.MoveTo({buf_b[0u].sx, buf_b[0u].sy});
                        for (keel::usize k = 1u; k < np; ++k) {
                            poly_path.LineTo({buf_b[k].sx, buf_b[k].sy});
                        }
                        poly_path.Close();
                        // Draw a tiny matching anti-seam stroke so adjacent bands never show subpixel hairline gaps
                        canvas.DrawPath(poly_path, guikit::PathPaint{
                            .fillColor = band_col,
                            .strokeColor = band_col,
                            .strokeWidthPx = 0.6f,
                            .renderFill = true,
                            .renderStroke = true
                        });
                    }
                }
            }
        }
    }

    // 2. Contour isolines (marching squares)
    if (s.line_style == WireLineStyle::None) return;
    const keel::f32 lw = keel::max(0.75f, s.line_width);

    for (keel::usize li = 0u; li < levels.size(); ++li) {
        const keel::f64 lv = levels[li];
        const guikit::Color line_col = s.contour_filled
            ? ((s.edge_mode == WireColorMode::Fixed)
                ? toGuiColor(s.edge_color, 210u)
                : guikit::Color(30u, 33u, 38u, 210u))
            : ((s.edge_mode == WireColorMode::Fixed && s.face_mode == WireColorMode::None)
                ? toGuiColor(s.edge_color, 255u)
                : sampleColormapLut(ax.colormap_lut.as_ref(), lv, clo, chi, 255u));

        for (keel::usize r = 0u; r + 1u < rows; ++r) {
            for (keel::usize c = 0u; c + 1u < cols; ++c) {
                const keel::usize i00 = r * cols + c;
                const keel::usize i01 = r * cols + (c + 1u);
                const keel::usize i11 = (r + 1u) * cols + (c + 1u);
                const keel::usize i10 = (r + 1u) * cols + c;
                const keel::f64 z0 = s.z[i00];
                const keel::f64 z1 = s.z[i01];
                const keel::f64 z2 = s.z[i11];
                const keel::f64 z3 = s.z[i10];
                if (!keel::is_finite(z0) || !keel::is_finite(z1) || !keel::is_finite(z2) || !keel::is_finite(z3)) {
                    continue;
                }

                keel::u32 mask = 0u;
                if (z0 >= lv) mask |= 1u;
                if (z1 >= lv) mask |= 2u;
                if (z2 >= lv) mask |= 4u;
                if (z3 >= lv) mask |= 8u;
                if (mask == 0u || mask == 15u) continue;

                auto interpEdge = [&](keel::usize ia, keel::usize ib, keel::f64 za, keel::f64 zb) -> guikit::Vec2 {
                    const keel::f64 dz = zb - za;
                    const keel::f32 t = (keel::abs(dz) > 1e-15)
                        ? keel::as<keel::f32>(keel::clamp((lv - za) / dz, 0.0, 1.0))
                        : 0.5f;
                    return {
                        sxs[ia] + (sxs[ib] - sxs[ia]) * t,
                        sys[ia] + (sys[ib] - sys[ia]) * t
                    };
                };

                const guikit::Vec2 e_bot = interpEdge(i00, i01, z0, z1);
                const guikit::Vec2 e_rgt = interpEdge(i01, i11, z1, z2);
                const guikit::Vec2 e_top = interpEdge(i10, i11, z3, z2);
                const guikit::Vec2 e_lft = interpEdge(i00, i10, z0, z3);

                auto seg = [&](guikit::Vec2 a, guikit::Vec2 b) {
                    MarkerPainter::drawStyledSegment(canvas, a, b, s.line_style, line_col, lw);
                };

                switch (mask) {
                case 1u:
                case 14u: seg(e_lft, e_bot); break;
                case 2u:
                case 13u: seg(e_bot, e_rgt); break;
                case 3u:
                case 12u: seg(e_lft, e_rgt); break;
                case 4u:
                case 11u: seg(e_rgt, e_top); break;
                case 6u:
                case 9u:  seg(e_bot, e_top); break;
                case 7u:
                case 8u:  seg(e_lft, e_top); break;
                case 5u: {
                    const keel::f64 center = 0.25 * (z0 + z1 + z2 + z3);
                    if (center >= lv) { seg(e_lft, e_top); seg(e_bot, e_rgt); }
                    else              { seg(e_lft, e_bot); seg(e_rgt, e_top); }
                    break;
                }
                case 10u: {
                    const keel::f64 center = 0.25 * (z0 + z1 + z2 + z3);
                    if (center >= lv) { seg(e_lft, e_bot); seg(e_rgt, e_top); }
                    else              { seg(e_lft, e_top); seg(e_bot, e_rgt); }
                    break;
                }
                default: break;
                }
            }
        }
    }
}

void drawPatch2D(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const WireSeriesData& s
) {
    const guikit::Rect pr = box.plot_rect;
    const keel::usize vpf = keel::max<keel::usize>(1u, keel::as<keel::usize>(s.grid_rows));
    const keel::usize nf = (s.grid_cols > 0u) ? keel::as<keel::usize>(s.grid_cols) : (s.x.size() / vpf);
    if (nf == 0u || s.x.size() < vpf || s.y.size() < vpf) return;

    const bool ry = s.right_y_axis && ax.yy_enabled;
    const keel::f64 y_lo = ry ? state.y2_lo : state.y_lo;
    const keel::f64 y_hi = ry ? state.y2_hi : state.y_hi;
    const bool y_log = ry ? ax.y2_log : ax.y_log;

    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    const bool render_fill = (s.face_mode != WireColorMode::None) && (alpha > 0u);
    const bool render_stroke = (s.edge_mode != WireColorMode::None) && (s.line_style != WireLineStyle::None);
    const guikit::Color stroke_col = render_stroke ? toGuiColor(s.edge_color, 235u) : guikit::Color(0u, 0u, 0u, 0u);
    const keel::f64 clo = ax.c_lo;
    const keel::f64 chi = (ax.c_hi > ax.c_lo) ? ax.c_hi : (clo + 1.0);

    guikit::VectorPath path;
    keel::Array<guikit::Vec2> ring;
    ring.reserve(vpf);

    for (keel::usize f = 0u; f < nf; ++f) {
        ring.clear();
        const keel::usize base = f * vpf;
        for (keel::usize k = 0u; k < vpf && (base + k) < s.x.size() && (base + k) < s.y.size(); ++k) {
            const keel::f64 xv = s.x[base + k];
            const keel::f64 yv = s.y[base + k];
            if (!keel::is_finite(xv) || !keel::is_finite(yv)) continue;
            const keel::f32 sx = TickEngine::dataToScreenX(xv, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
            const keel::f32 sy = TickEngine::dataToScreenY(yv, y_lo, y_hi, y_log, ax.y_reverse, pr);
            if (keel::is_finite(sx) && keel::is_finite(sy)) {
                ring.push_back({sx, sy});
            }
        }
        if (ring.size() < 2u) continue;

        guikit::Color fc(0u, 0u, 0u, 0u);
        if (render_fill) {
            if (s.face_mode == WireColorMode::Fixed || s.cdata.empty()) {
                fc = toGuiColor(s.face_color, alpha);
            } else {
                const keel::f64 cv = (f < s.cdata.size()) ? s.cdata[f] : s.cdata[0u];
                fc = sampleColormapLut(ax.colormap_lut.as_ref(), cv, clo, chi, alpha);
            }
        }

        if (ring.size() == 2u) {
            if (render_stroke) {
                MarkerPainter::drawStyledSegment(canvas, ring[0u], ring[1u], s.line_style, stroke_col, keel::max(0.75f, s.line_width));
            }
            continue;
        }

        path.Clear();
        path.AddClosedRing(ring.as_ref());
        canvas.DrawPath(path, guikit::PathPaint{
            .fillColor = fc,
            .strokeColor = stroke_col,
            .strokeWidthPx = keel::max(0.75f, s.line_width),
            .renderFill = render_fill,
            .renderStroke = render_stroke,
            .dashed = (s.line_style == WireLineStyle::Dashed || s.line_style == WireLineStyle::Dotted || s.line_style == WireLineStyle::DashDot),
            .dashOnPx = (s.line_style == WireLineStyle::Dotted) ? 2.0f : 5.5f,
            .dashOffPx = 3.5f
        });
    }
}

void drawRectangle2D(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    const WireSeriesData& s
) {
    if (s.x.size() < 4u) return;
    const guikit::Rect pr = box.plot_rect;
    const bool ry = s.right_y_axis && ax.yy_enabled;
    const keel::f64 y_lo = ry ? state.y2_lo : state.y_lo;
    const keel::f64 y_hi = ry ? state.y2_hi : state.y_hi;
    const bool y_log = ry ? ax.y2_log : ax.y_log;

    const keel::f64 rx_d = s.x[0u];
    const keel::f64 ry_d = s.x[1u];
    const keel::f64 rw_d = s.x[2u];
    const keel::f64 rh_d = s.x[3u];

    const keel::f32 sx0 = TickEngine::dataToScreenX(rx_d, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
    const keel::f32 sx1 = TickEngine::dataToScreenX(rx_d + rw_d, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
    const keel::f32 sy0 = TickEngine::dataToScreenY(ry_d, y_lo, y_hi, y_log, ax.y_reverse, pr);
    const keel::f32 sy1 = TickEngine::dataToScreenY(ry_d + rh_d, y_lo, y_hi, y_log, ax.y_reverse, pr);
    if (!keel::is_finite(sx0) || !keel::is_finite(sx1) || !keel::is_finite(sy0) || !keel::is_finite(sy1)) return;

    const keel::f32 px = keel::min(sx0, sx1);
    const keel::f32 py = keel::min(sy0, sy1);
    const keel::f32 pw = keel::max(1.0f, keel::abs(sx1 - sx0));
    const keel::f32 ph = keel::max(1.0f, keel::abs(sy1 - sy0));

    const keel::f64 curv_x = (!s.aux1.empty()) ? keel::clamp(s.aux1[0u], 0.0, 1.0) : 0.0;
    const keel::f64 curv_y = (s.aux1.size() >= 2u) ? keel::clamp(s.aux1[1u], 0.0, 1.0) : curv_x;

    const keel::u8 alpha = keel::as<keel::u8>(
        keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(0), keel::i64(255))
    );
    const guikit::Color fc = (s.face_mode == WireColorMode::None)
        ? guikit::Color(0u, 0u, 0u, 0u)
        : toGuiColor(s.face_color, alpha);
    const guikit::Color ec = (s.edge_mode == WireColorMode::None || s.line_style == WireLineStyle::None)
        ? guikit::Color(0u, 0u, 0u, 0u)
        : toGuiColor(s.edge_color, 245u);
    const keel::f32 sw = (ec.a > 0u) ? keel::max(0.75f, s.line_width) : 0.0f;

    // Full ellipse (`Curvature = [1, 1]`)
    if (curv_x > 0.96 && curv_y > 0.96) {
        constexpr keel::usize kSegs = 48u;
        guikit::VectorPath path;
        path.Reserve(kSegs + 2u, kSegs);
        const keel::f32 cx = px + pw * 0.5f;
        const keel::f32 cy = py + ph * 0.5f;
        for (keel::usize i = 0u; i < kSegs; ++i) {
            const keel::f32 ang = keel::as<keel::f32>(i) * (6.2831853f / keel::as<keel::f32>(kSegs));
            const guikit::Vec2 pt{cx + 0.5f * pw * keel::cos(ang), cy + 0.5f * ph * keel::sin(ang)};
            if (i == 0u) path.MoveTo(pt);
            else path.LineTo(pt);
        }
        path.Close();
        canvas.DrawPath(path, guikit::PathPaint{
            .fillColor = fc,
            .strokeColor = ec,
            .strokeWidthPx = sw,
            .renderFill = (fc.a > 0u),
            .renderStroke = (ec.a > 0u)
        });
        return;
    }

    const keel::f32 rad = 0.5f * keel::min(pw * keel::as<keel::f32>(curv_x), ph * keel::as<keel::f32>(curv_y));
    canvas.DrawRoundRect(guikit::Rect(px, py, pw, ph), rad, fc, ec, sw);
}

} // namespace

void MatrixContourRenderer::drawMatrixAndContourSeries(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box,
    guikit::Color fig_bg
) {
    if (box.plot_rect.w <= 2.0f || box.plot_rect.h <= 2.0f) return;
    canvas.PushClip(box.plot_rect);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const WireSeriesData& s = ax.series[si];
        if (!s.visible) continue;

        switch (s.kind) {
        case WireChartKind::ImageIndexed:
        case WireChartKind::ImageRgb:
        case WireChartKind::Heatmap:
            drawImageOrHeatmap(canvas, ax, state, box, s, fig_bg);
            break;
        case WireChartKind::Surface:
            if (!ax.is_3d) {
                drawSurface2D(canvas, ax, state, box, s);
            }
            break;
        case WireChartKind::Contour:
            if (!ax.is_3d) {
                drawContour2D(canvas, ax, state, box, s);
            }
            break;
        case WireChartKind::Patch:
            if (!s.is_3d && !ax.is_3d) {
                drawPatch2D(canvas, ax, state, box, s);
            }
            break;
        case WireChartKind::Rectangle:
            drawRectangle2D(canvas, ax, state, box, s);
            break;
        default:
            break;
        }
    }

    canvas.PopClip();
}

void MatrixContourRenderer::drawScatterAndQuiverSeries(
    guikit::ICanvas& canvas,
    const WireAxesData& ax,
    const AxesInteractiveState& state,
    const ResolvedAxesBox& box
) {
    const guikit::Rect pr = box.plot_rect;
    if (pr.w <= 2.0f || pr.h <= 2.0f) return;

    canvas.PushClip(pr);

    for (keel::usize si = 0u; si < ax.series.size(); ++si) {
        const WireSeriesData& s = ax.series[si];
        if (!s.visible || s.is_3d) continue;

        const bool ry = s.right_y_axis && ax.yy_enabled;
        const keel::f64 y_lo = ry ? state.y2_lo : state.y_lo;
        const keel::f64 y_hi = ry ? state.y2_hi : state.y_hi;
        const bool y_log = ry ? ax.y2_log : ax.y_log;

        if (s.kind == WireChartKind::Scatter) {
            const keel::usize n = keel::min(s.x.size(), s.y.size());
            if (n == 0u) continue;

            const keel::StringRef mk = s.marker.empty() ? keel::StringRef("o") : s.marker.as_ref();
            const keel::u8 alpha = keel::as<keel::u8>(
                keel::clamp(keel::round_i64(keel::as<keel::f64>(s.face_alpha) * 255.0), keel::i64(20), keel::i64(255))
            );
            const bool fill_marker = (s.marker_face_mode != WireColorMode::None) && (s.face_mode != WireColorMode::None || s.marker_face_mode == WireColorMode::Fixed || s.marker_face_mode == WireColorMode::Flat || s.marker_face_mode == WireColorMode::Auto);
            const keel::f64 clo = ax.c_lo;
            const keel::f64 chi = (ax.c_hi > ax.c_lo) ? ax.c_hi : (clo + 1.0);
            const keel::f32 base_diam = keel::clamp(s.marker_size, 2.5f, 40.0f);

            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f32 sx = TickEngine::dataToScreenX(s.x[i], state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sy = TickEngine::dataToScreenY(s.y[i], y_lo, y_hi, y_log, ax.y_reverse, pr);
                if (!keel::is_finite(sx) || !keel::is_finite(sy)) continue;
                if (sx < pr.x - 24.0f || sx > pr.Right() + 24.0f || sy < pr.y - 24.0f || sy > pr.Bottom() + 24.0f) {
                    continue;
                }

                // MATLAB `SizeData` is marker area in points^2 (default 36 -> sqrt(36) = 6 px diameter)
                keel::f32 diam = base_diam;
                if (i < s.sizes.size() && keel::is_finite(s.sizes[i]) && s.sizes[i] > 0.0) {
                    diam = keel::clamp(keel::as<keel::f32>(keel::sqrt(s.sizes[i])) * 1.15f, 2.0f, 64.0f);
                }

                guikit::Color pt_col = toGuiColor(s.color, alpha);
                if (s.cdata_cols == 3u && (i * 3u + 2u) < s.cdata.size()) {
                    const keel::u8 r8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 0u] * 255.0), keel::i64(0), keel::i64(255)));
                    const keel::u8 g8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 1u] * 255.0), keel::i64(0), keel::i64(255)));
                    const keel::u8 b8 = keel::as<keel::u8>(keel::clamp(keel::round_i64(s.cdata[i * 3u + 2u] * 255.0), keel::i64(0), keel::i64(255)));
                    pt_col = guikit::Color(r8, g8, b8, alpha);
                } else if (s.cdata_cols == 1u && i < s.cdata.size()) {
                    pt_col = sampleColormapLut(ax.colormap_lut.as_ref(), s.cdata[i], clo, chi, alpha);
                } else if (s.marker_edge_mode == WireColorMode::Fixed) {
                    pt_col = toGuiColor(s.marker_edge_color, alpha);
                }

                const guikit::Color face_col = (s.marker_face_mode == WireColorMode::Fixed)
                    ? toGuiColor(s.marker_face_color, alpha)
                    : guikit::Color(pt_col.r, pt_col.g, pt_col.b, keel::as<keel::u8>((keel::as<keel::u32>(alpha) * 190u) / 255u));

                MarkerPainter::drawMarker(
                    canvas,
                    {sx, sy},
                    mk,
                    0.5f * diam,
                    pt_col,
                    s.marker_edge_mode != WireColorMode::None,
                    face_col,
                    fill_marker,
                    keel::max(1.0f, s.line_width)
                );
            }
        } else if (s.kind == WireChartKind::Quiver) {
            const keel::usize n = keel::min(keel::min(s.x.size(), s.y.size()), keel::min(s.aux1.size(), s.aux2.size()));
            if (n == 0u) continue;

            // Compute MATLAB-style auto-scale so arrows fit ~90% of average neighbor spacing
            keel::f64 scale = 1.0;
            if (s.quiver_autoscale) {
                keel::f64 xmin = keel::Limits<keel::f64>::infinity();
                keel::f64 xmax = -keel::Limits<keel::f64>::infinity();
                keel::f64 ymin = keel::Limits<keel::f64>::infinity();
                keel::f64 ymax = -keel::Limits<keel::f64>::infinity();
                keel::f64 len_sq_sum = 0.0;
                keel::usize valid_n = 0u;
                for (keel::usize i = 0u; i < n; ++i) {
                    const keel::f64 xv = s.x[i], yv = s.y[i], uv = s.aux1[i], vv = s.aux2[i];
                    if (!keel::is_finite(xv) || !keel::is_finite(yv) || !keel::is_finite(uv) || !keel::is_finite(vv)) continue;
                    xmin = keel::min(xmin, xv); xmax = keel::max(xmax, xv);
                    ymin = keel::min(ymin, yv); ymax = keel::max(ymax, yv);
                    len_sq_sum += uv * uv + vv * vv;
                    ++valid_n;
                }
                if (valid_n > 0u && len_sq_sum > 1e-24) {
                    const keel::f64 side = keel::max(1.0, keel::sqrt(keel::as<keel::f64>(valid_n)) - 1.0);
                    const keel::f64 dx = (xmax > xmin) ? ((xmax - xmin) / side) : 1.0;
                    const keel::f64 dy = (ymax > ymin) ? ((ymax - ymin) / side) : 1.0;
                    keel::f64 norm_sq = 0.0;
                    for (keel::usize i = 0u; i < n; ++i) {
                        const keel::f64 uv = s.aux1[i], vv = s.aux2[i];
                        if (!keel::is_finite(uv) || !keel::is_finite(vv)) continue;
                        const keel::f64 nu = uv / keel::max(1e-12, dx);
                        const keel::f64 nv = vv / keel::max(1e-12, dy);
                        norm_sq += nu * nu + nv * nv;
                    }
                    const keel::f64 rms = keel::sqrt(norm_sq / keel::as<keel::f64>(valid_n));
                    if (rms > 1e-12) {
                        scale = s.quiver_scale / rms;
                    }
                }
            }

            const guikit::Color col = toGuiColor(s.color, 240u);
            const keel::f32 lw = keel::max(1.0f, s.line_width);

            for (keel::usize i = 0u; i < n; ++i) {
                const keel::f64 x0 = s.x[i];
                const keel::f64 y0 = s.y[i];
                const keel::f64 u = s.aux1[i] * scale;
                const keel::f64 v = s.aux2[i] * scale;
                if (!keel::is_finite(x0) || !keel::is_finite(y0) || !keel::is_finite(u) || !keel::is_finite(v)) continue;

                const keel::f32 sx0 = TickEngine::dataToScreenX(x0, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sy0 = TickEngine::dataToScreenY(y0, y_lo, y_hi, y_log, ax.y_reverse, pr);
                const keel::f32 sx1 = TickEngine::dataToScreenX(x0 + u, state.x_lo, state.x_hi, ax.x_log, ax.x_reverse, pr);
                const keel::f32 sy1 = TickEngine::dataToScreenY(y0 + v, y_lo, y_hi, y_log, ax.y_reverse, pr);
                if (!keel::is_finite(sx0) || !keel::is_finite(sy0) || !keel::is_finite(sx1) || !keel::is_finite(sy1)) continue;

                const keel::f32 dx_px = sx1 - sx0;
                const keel::f32 dy_px = sy1 - sy0;
                const keel::f32 len_px = keel::sqrt(dx_px * dx_px + dy_px * dy_px);
                if (len_px < 0.75f) continue;

                canvas.DrawLine({sx0, sy0}, {sx1, sy1}, col, lw);

                const keel::f32 head_len = keel::clamp(len_px * 0.28f, 3.0f, 9.0f);
                const keel::f32 ux = dx_px / len_px;
                const keel::f32 uy = dy_px / len_px;
                const keel::f32 px_n = -uy;
                const keel::f32 py_n = ux;
                const guikit::Vec2 w1{sx1 - ux * head_len + px_n * (head_len * 0.45f), sy1 - uy * head_len + py_n * (head_len * 0.45f)};
                const guikit::Vec2 w2{sx1 - ux * head_len - px_n * (head_len * 0.45f), sy1 - uy * head_len - py_n * (head_len * 0.45f)};
                canvas.DrawLine({sx1, sy1}, w1, col, lw);
                canvas.DrawLine({sx1, sy1}, w2, col, lw);
            }
        }
    }

    canvas.PopClip();
}

} // namespace numkit::ide
