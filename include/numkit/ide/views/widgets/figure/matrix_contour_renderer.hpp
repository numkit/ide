#pragma once

#include <guikit/backend/i_canvas.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>

namespace numkit::ide {

/// Renders 2D matrix, field, geometric, and scatter series:
/// `ImageIndexed`, `ImageRgb`, `Heatmap`, 2D `Surface` (`pcolor`), `Contour`/`Contourf`,
/// `Patch` (`patch`/`fill`/`pie`), `Rectangle`, `Scatter`, and `Quiver`.
class MatrixContourRenderer {
public:
    /// Draws raster/grid underlay series (`ImageIndexed`, `ImageRgb`, `Heatmap`, 2D `Surface`, `Contour`/`Contourf`, `Patch`, `Rectangle`).
    static void drawMatrixAndContourSeries(
        guikit::ICanvas& canvas,
        const WireAxesData& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        guikit::Color fig_bg = guikit::Color::DefaultLightInk()
    );

    /// Draws point-cloud and vector-field series (`Scatter`, `Quiver`) above lines/surfaces.
    static void drawScatterAndQuiverSeries(
        guikit::ICanvas& canvas,
        const WireAxesData& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box
    );
};

} // namespace numkit::ide
