#pragma once

#include <guikit/backend/i_canvas.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>

namespace numkit::ide {

/// Renders `PolarAxes` (circular backdrop, radial rings, angular spokes, labels,
/// `polarplot`, `polarscatter`, `polarhistogram`, and polar `stem`).
class PolarRenderer {
public:
    static void drawPolarAxes(
        guikit::ICanvas& canvas,
        const WireAxesData& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        bool is_active_axes,
        guikit::Color fig_bg,
        guikit::Color active_accent = guikit::Color(0u, 122u, 204u, 150u)
    );

    /// Converts screen coordinates inside `box.plot_rect` into polar `(theta_rad, r)`.
    /// Returns `true` if `pt` lies inside the polar circle.
    [[nodiscard]] static bool screenToPolar(
        guikit::Vec2 pt,
        const WireAxesData& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        keel::f64& out_theta_deg,
        keel::f64& out_r
    ) noexcept;
};

} // namespace numkit::ide
