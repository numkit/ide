#pragma once

#include <guikit/backend/i_canvas.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>

namespace numkit::ide {

/// Renders 3D Cartesian axes (`view(az, el)`), back-facing 3D box walls & grids,
/// outward projected X/Y/Z ticks & labels, and depth-sorted 3D series:
/// `surf`/`surfc`, `mesh`/`meshc`, `plot3`, `scatter3`, `stem3`, `quiver3`,
/// 3D `patch`/`waterfall`, 3D `contour3`, and 3D `histogram2`/`bar3`.
class Surface3DRenderer {
public:
    static void drawAxes3D(
        guikit::ICanvas& canvas,
        const WireAxesData& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        bool is_active_axes,
        guikit::Color fig_bg,
        guikit::Color active_accent = guikit::Color(0u, 122u, 204u, 120u)
    );
};

} // namespace numkit::ide
