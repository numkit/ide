#pragma once

#include <guikit/core/geometry.hpp>
#include <guikit/graphics/color.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/string.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Interactive navigation / inspection tool selected on the Figure toolbar.
enum class FigureTool : keel::u8 {
    Pan = 0u,
    BoxZoom = 1u,
    ZoomIn = 2u,
    ZoomOut = 3u,
    DataCursor = 4u,
    Orbit3D = 5u,
};

/// Saved viewport snapshot for Back / Forward zoom & camera history.
struct AxesLimitsSnapshot {
    keel::f64 x_lo = 0.0;
    keel::f64 x_hi = 1.0;
    keel::f64 y_lo = 0.0;
    keel::f64 y_hi = 1.0;
    keel::f64 y2_lo = 0.0;
    keel::f64 y2_hi = 1.0;
    keel::f64 z_lo = 0.0;
    keel::f64 z_hi = 1.0;
    keel::f64 r_lo = 0.0;
    keel::f64 r_hi = 1.0;
    keel::f64 view_az = 0.0;
    keel::f64 view_el = 90.0;
};

/// Pinned or hovered data-cursor callout card anchored in data space.
struct FigureDataTip {
    keel::i32 axes_node_id = -1;
    keel::i32 series_node_id = -1;
    keel::u64 point_index = 0u;
    keel::f64 x = 0.0;
    keel::f64 y = 0.0;
    keel::f64 z = 0.0;
    keel::f64 c = 0.0;
    bool has_z = false;
    bool has_c = false;
    bool right_y = false;
    WireRgb color{0u, 114u, 189u};
    keel::String label{};

    [[nodiscard]] FigureDataTip clone() const {
        FigureDataTip out;
        out.axes_node_id = axes_node_id;
        out.series_node_id = series_node_id;
        out.point_index = point_index;
        out.x = x;
        out.y = y;
        out.z = z;
        out.c = c;
        out.has_z = has_z;
        out.has_c = has_c;
        out.right_y = right_y;
        out.color = color;
        out.label = label.clone();
        return out;
    }
};

/// Resolved screen-space geometry for a single `WireAxesData` subplot/tile.
struct ResolvedAxesBox {
    keel::i32 axes_node_id = -1;
    guikit::Rect outer_rect{};
    guikit::Rect plot_rect{};
    guikit::Rect colorbar_rect{};
    guikit::Rect legend_rect{};
    bool has_colorbar = false;
    bool colorbar_horizontal = false;
    bool has_legend = false;
};

/// Client-side interactive state per axes (instant 60+ FPS pan/zoom/orbit + undo/redo view stack).
struct AxesInteractiveState {
    keel::i32 axes_node_id = -1;
    bool has_local_limits = false;
    bool has_local_view = false;
    bool lod_refresh_needed = false;

    keel::f64 x_lo = 0.0;
    keel::f64 x_hi = 1.0;
    keel::f64 y_lo = 0.0;
    keel::f64 y_hi = 1.0;
    keel::f64 y2_lo = 0.0;
    keel::f64 y2_hi = 1.0;
    keel::f64 z_lo = 0.0;
    keel::f64 z_hi = 1.0;
    keel::f64 r_lo = 0.0;
    keel::f64 r_hi = 1.0;
    keel::f64 view_az = 0.0;
    keel::f64 view_el = 90.0;

    keel::Array<AxesLimitsSnapshot> history{};
    keel::usize history_pos = 0u;

    void syncFromWireIfIdle(const WireAxesData& ax) noexcept {
        if (!has_local_limits) {
            x_lo = ax.x_lo;
            x_hi = ax.x_hi;
            y_lo = ax.y_lo;
            y_hi = ax.y_hi;
            y2_lo = ax.y2_lo;
            y2_hi = ax.y2_hi;
            z_lo = ax.z_lo;
            z_hi = ax.z_hi;
            r_lo = ax.r_lo;
            r_hi = ax.r_hi;
        }
        if (!has_local_view) {
            view_az = ax.view_az;
            view_el = ax.view_el;
        }
        if (history.empty()) {
            history.push_back(currentSnapshot());
            history_pos = 0u;
        }
    }

    [[nodiscard]] AxesLimitsSnapshot currentSnapshot() const noexcept {
        return AxesLimitsSnapshot{
            x_lo, x_hi, y_lo, y_hi, y2_lo, y2_hi, z_lo, z_hi, r_lo, r_hi, view_az, view_el
        };
    }

    void pushHistorySnapshot() {
        const AxesLimitsSnapshot snap = currentSnapshot();
        while (history.size() > history_pos + 1u) {
            history.pop_back();
        }
        if (!history.empty()) {
            const AxesLimitsSnapshot& prev = history.back();
            if (prev.x_lo == snap.x_lo && prev.x_hi == snap.x_hi &&
                prev.y_lo == snap.y_lo && prev.y_hi == snap.y_hi &&
                prev.r_lo == snap.r_lo && prev.r_hi == snap.r_hi &&
                prev.view_az == snap.view_az && prev.view_el == snap.view_el) {
                return;
            }
        }
        if (history.size() >= 64u) {
            history.erase(0u);
        }
        history.push_back(snap);
        history_pos = history.size() - 1u;
    }

    void applySnapshot(const AxesLimitsSnapshot& s) noexcept {
        x_lo = s.x_lo;
        x_hi = s.x_hi;
        y_lo = s.y_lo;
        y_hi = s.y_hi;
        y2_lo = s.y2_lo;
        y2_hi = s.y2_hi;
        z_lo = s.z_lo;
        z_hi = s.z_hi;
        r_lo = s.r_lo;
        r_hi = s.r_hi;
        view_az = s.view_az;
        view_el = s.view_el;
        has_local_limits = true;
        has_local_view = true;
        lod_refresh_needed = true;
    }
};

/// Retained CPU base-layer pixel cache (`ICanvas::CaptureRegion` / `RestoreRegion`) for 0-cost overlays.
struct FigureBaseLayerCache {
    keel::Array<keel::u32> pixels{};
    keel::u32 width = 0u;
    keel::u32 height = 0u;
    guikit::Rect rect{};
    keel::u64 state_hash = 0u;
    bool valid = false;

    void invalidate() noexcept {
        valid = false;
    }
};

[[nodiscard]] constexpr guikit::Color toGuiColor(WireRgb c, keel::u8 alpha = 255u) noexcept {
    return guikit::Color(c.r, c.g, c.b, alpha);
}

/// Evaluates whether a figure/axes surface (`c`) is dark using linear WCAG sRGB relative luminance (`< 0.25`).
[[nodiscard]] constexpr bool isDarkFigureSurface(guikit::Color c) noexcept {
    return c.IsDarkSurface();
}

/// Resolves the primary axes/ruler/title ink color against `fig_bg`.
[[nodiscard]] constexpr guikit::Color resolveFigureInk(guikit::Color fig_bg) noexcept {
    return isDarkFigureSurface(fig_bg)
        ? guikit::Color(226u, 232u, 240u, 255u)
        : guikit::Color(38u, 38u, 38u, 255u);
}

/// Resolves a subtle grid/cell-border stroke against `surface_bg`.
[[nodiscard]] constexpr guikit::Color resolveFigureSubtleStroke(guikit::Color surface_bg, keel::u8 alpha) noexcept {
    return isDarkFigureSurface(surface_bg)
        ? guikit::Color::DefaultLightInk().WithAlpha(alpha)
        : guikit::Color(38u, 38u, 38u, alpha);
}

[[nodiscard]] inline guikit::Color sampleColormapLut(
    keel::ArrayRef<WireRgb> lut,
    keel::f64 val,
    keel::f64 c_lo,
    keel::f64 c_hi,
    keel::u8 alpha = 255u
) noexcept {
    if (lut.empty()) {
        return guikit::Color(0u, 114u, 189u, alpha);
    }
    const keel::f64 span = (c_hi > c_lo) ? (c_hi - c_lo) : 1.0;
    keel::f64 t = (val - c_lo) / span;
    if (!(t >= 0.0)) t = 0.0;
    if (t > 1.0) t = 1.0;
    const keel::usize idx = keel::as<keel::usize>(t * keel::as<keel::f64>(lut.size() - 1u) + 0.5);
    const WireRgb rgb = lut[idx < lut.size() ? idx : (lut.size() - 1u)];
    return guikit::Color(rgb.r, rgb.g, rgb.b, alpha);
}

} // namespace numkit::ide
