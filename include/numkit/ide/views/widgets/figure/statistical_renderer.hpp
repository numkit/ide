#pragma once

#include <guikit/backend/i_canvas.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>

namespace numkit::ide {

/// Renders 2D statistical chart series (`Bar` / `Barh` grouped & stacked, `Histogram`, 2D `Histogram2`, `BoxChart`).
class StatisticalRenderer {
public:
    static void drawStatisticalSeries(
        guikit::ICanvas& canvas,
        const WireAxesData& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        guikit::Color fig_bg = guikit::Color::DefaultLightInk()
    );
};

} // namespace numkit::ide
