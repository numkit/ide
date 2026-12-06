#pragma once

#include <guikit/backend/i_canvas.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/graphics/color.hpp>
#include <keel/core.h>
#include <keel/string.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Shared vector painter for MATLAB line styles (`-`, `--`, `:`, `-.`) and all 13 MATLAB point markers.
class MarkerPainter {
public:
    static void drawStyledSegment(
        guikit::ICanvas& canvas,
        guikit::Vec2 p0,
        guikit::Vec2 p1,
        WireLineStyle style,
        guikit::Color color,
        keel::f32 width_px
    );

    static void drawStyledPolyline(
        guikit::ICanvas& canvas,
        keel::ArrayRef<guikit::Vec2> pts,
        WireLineStyle style,
        guikit::Color color,
        keel::f32 width_px
    );

    static void drawMarker(
        guikit::ICanvas& canvas,
        guikit::Vec2 center,
        keel::StringRef marker,
        keel::f32 radius_px,
        guikit::Color edge_color,
        bool draw_edge,
        guikit::Color face_color,
        bool draw_face,
        keel::f32 stroke_px = 1.25f
    );
};

} // namespace numkit::ide
