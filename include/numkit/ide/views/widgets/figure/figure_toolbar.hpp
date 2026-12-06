#pragma once

#include <guikit/context.hpp>
#include <guikit/style/state_color.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/figure_types.hpp>

namespace numkit::ide {

/// Action callbacks dispatched by `FigureToolbar`.
struct FigureToolbarCallbacks {
    keel::Function<void(keel::i32 fig_node_id)> on_select_figure{};
    keel::Function<void()> on_new_figure{};
    keel::Function<void(FigureTool tool)> on_select_tool{};
    keel::Function<void(keel::f64 zoom_factor)> on_step_zoom{};
    keel::Function<void()> on_restore_view{};
    keel::Function<void()> on_history_back{};
    keel::Function<void()> on_history_forward{};
    keel::Function<void(bool major_on, bool minor_on)> on_set_grid{};
    keel::Function<void()> on_toggle_legend{};
    keel::Function<void()> on_toggle_colorbar{};
    keel::Function<void(keel::StringRef cmap_name)> on_select_colormap{};
    keel::Function<void()> on_clear_figure{};
    keel::Function<void(FigureExportFormat fmt)> on_export{};
    keel::Function<void()> on_popout{};
};

/// Scientific MATLAB-style Figure toolbar: Figure switcher, Pan/Zoom/Cursor/Orbit tools, Grid/Legend/Colorbar/Colormap controls, and Export.
class FigureToolbar {
public:
    static void render(
        guikit::Context& ui,
        const EngineSession& session,
        keel::i32 active_fig_id,
        const WireAxesData* active_axes,
        FigureTool active_tool,
        bool can_back,
        bool can_forward,
        bool show_fig_switcher,
        bool show_popout_button,
        guikit::Border border,
        const FigureToolbarCallbacks& cb
    );
};

} // namespace numkit::ide
