#pragma once

#include <guikit/backend/i_canvas.hpp>
#include <guikit/core/geometry.hpp>
#include <keel/array.h>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>

namespace numkit::ide {

/// Computes screen-space subplot, colorbar, legend, and aspect-constrained plot rectangles inside a Figure canvas.
class AxesLayout {
public:
    static void computeFigureLayout(
        const FigureViewResponse& fig,
        keel::ArrayRef<AxesInteractiveState> interactive_states,
        guikit::Rect canvas_bounds,
        guikit::ICanvas* canvas,
        guikit::Rect& out_super_title_rect,
        keel::Array<ResolvedAxesBox>& out_boxes,
        keel::i32 focused_axes_id = -1
    );
};

} // namespace numkit::ide
