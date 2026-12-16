#pragma once

#include <guikit/backend/i_canvas.hpp>
#include <guikit/style/theme.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>

namespace numkit::ide {

/// Renders Cartesian 2D axes backdrop, major/minor grids, rulers/labels, `yyaxis`, and 1D/2D signal series
/// (`Line`, `Stairs`, `Stem`, `Area`, `ErrorBar`, `ConstantLine`, and `Text`).
class Cartesian2DRenderer {
public:
    static void drawBackdropAndGrids(
        guikit::ICanvas& canvas,
        const WireAxesData& ax,
        const AxesInteractiveState& st,
        const ResolvedAxesBox& box,
        guikit::Color fig_bg
    );

    static void drawSignalSeries(
        guikit::ICanvas& canvas,
        const WireAxesData& ax,
        const AxesInteractiveState& st,
        const ResolvedAxesBox& box,
        guikit::Color fig_bg
    );

    static void drawAxesBorderAndTitles(
        guikit::ICanvas& canvas,
        const WireAxesData& ax,
        const AxesInteractiveState& st,
        const ResolvedAxesBox& box,
        bool is_active_axes,
        guikit::Color fig_bg,
        guikit::Color active_accent = guikit::Color(0u, 122u, 204u, 220u)
    );
};

} // namespace numkit::ide
