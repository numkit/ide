#pragma once

#include <guikit/core/geometry.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/ref.h>
#include <keel/string.h>

namespace numkit::ide {

/// Major & minor tick values, formatted labels, and optional scientific `×10^k` scale factor.
struct ComputedAxisTicks {
    keel::Array<keel::f64> major_values{};
    keel::Array<keel::String> major_labels{};
    keel::Array<keel::f64> minor_values{};
    keel::i32 sci_exponent = 0;
};

/// Polar radius & angular tick specification.
struct ComputedPolarTicks {
    keel::Array<keel::f64> r_values{};
    keel::Array<keel::String> r_labels{};
    keel::Array<keel::f64> theta_deg{};
    keel::Array<keel::String> theta_labels{};
};

/// MATLAB-grade coordinate mapping and adaptive linear / logarithmic / polar tick generator.
class TickEngine {
public:
    [[nodiscard]] static ComputedAxisTicks computeLinear(
        keel::f64 lo,
        keel::f64 hi,
        keel::f32 span_px,
        bool is_horizontal,
        keel::ArrayRef<keel::f64> manual_ticks = {},
        keel::ArrayRef<keel::String> manual_labels = {}
    );

    [[nodiscard]] static ComputedAxisTicks computeLog10(
        keel::f64 lo,
        keel::f64 hi,
        keel::f32 span_px,
        keel::ArrayRef<keel::f64> manual_ticks = {},
        keel::ArrayRef<keel::String> manual_labels = {}
    );

    [[nodiscard]] static ComputedPolarTicks computePolar(
        keel::f64 r_lo,
        keel::f64 r_hi,
        keel::f32 radius_px,
        keel::ArrayRef<keel::f64> manual_r = {},
        keel::ArrayRef<keel::f64> manual_theta_deg = {},
        keel::ArrayRef<keel::String> manual_theta_labels = {}
    );

    [[nodiscard]] static keel::String formatValueCompact(keel::f64 v);

    /// Maps data `x` into screen X inside `plot_rect` (supports linear, log10, and `x_reverse`).
    [[nodiscard]] static keel::f32 dataToScreenX(
        keel::f64 x,
        keel::f64 x_lo,
        keel::f64 x_hi,
        bool x_log,
        bool x_reverse,
        guikit::Rect plot_rect
    ) noexcept;

    /// Maps data `y` into screen Y inside `plot_rect` (normal = bottom-up, `y_reverse` = top-down).
    [[nodiscard]] static keel::f32 dataToScreenY(
        keel::f64 y,
        keel::f64 y_lo,
        keel::f64 y_hi,
        bool y_log,
        bool y_reverse,
        guikit::Rect plot_rect
    ) noexcept;

    /// Inverse mapping from screen X inside `plot_rect` back to data X.
    [[nodiscard]] static keel::f64 screenToDataX(
        keel::f32 sx,
        keel::f64 x_lo,
        keel::f64 x_hi,
        bool x_log,
        bool x_reverse,
        guikit::Rect plot_rect
    ) noexcept;

    /// Inverse mapping from screen Y inside `plot_rect` back to data Y.
    [[nodiscard]] static keel::f64 screenToDataY(
        keel::f32 sy,
        keel::f64 y_lo,
        keel::f64 y_hi,
        bool y_log,
        bool y_reverse,
        guikit::Rect plot_rect
    ) noexcept;

    /// Zooms `[lo, hi]` around normalized anchor `t` in `[0, 1]` (`factor < 1` zooms in, `> 1` zooms out).
    static void zoomInterval(
        keel::f64& lo,
        keel::f64& hi,
        keel::f64 anchor_norm,
        keel::f64 factor,
        bool is_log,
        bool is_reverse
    ) noexcept;

    /// Pans `[lo, hi]` by normalized delta `delta_norm` (`dx_px / w` or `dy_px / h`).
    static void panInterval(
        keel::f64& lo,
        keel::f64& hi,
        keel::f64 delta_norm,
        bool is_log,
        bool is_reverse
    ) noexcept;
};

} // namespace numkit::ide
