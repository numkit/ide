#include <numkit/ide/views/widgets/figure/figure_toolbar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/menu_button.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/select.hpp>
#include <guikit/surfaces/toolbar.hpp>

namespace numkit::ide {

void FigureToolbar::render(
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
) {
    const auto figs = session.figures();

    if (auto tb = guikit::Toolbar(ui, {
        .style = guikit::ToolbarStyle::Header,
        .overflow = guikit::ToolbarOverflow::Clip,
        .gap = 6.0f,
        .padding = guikit::Padding::Symmetric(10.0f, 0.0f),
        .border = border,
        .size = guikit::UiSize::Sm
    })) {
        // ── 1. Navigation & Inspection Toolstrip ────────────────────────────
        const bool has_axes = (active_axes != nullptr);
        auto toolBtn = [&](keel::StringRef label, guikit::Icon ic, FigureTool tool, keel::StringRef tip) {
            const bool active = has_axes && (active_tool == tool);
            if (guikit::Button(ui, {
                .text = label,
                .icon = ic,
                .tooltip = tip,
                .disabled = !has_axes,
                .size = guikit::UiSize::Xs,
                .style = active ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
                .variant = active ? guikit::UiVariant::Primary : guikit::UiVariant::Default
            })) {
                if (cb.on_select_tool) cb.on_select_tool(tool);
            }
        };

        toolBtn("Pan", guikit::Icon{}, FigureTool::Pan, "Drag to pan axes (Mouse wheel zooms)");
        toolBtn("Box Zoom", guikit::Icon::Search(), FigureTool::BoxZoom, "Drag rectangle to zoom into region");
        toolBtn("Data Tip", guikit::Icon::Target(), FigureTool::DataCursor, "Inspect exact sample coordinates (Click to pin, Shift+Click for multiple)");
        toolBtn("3D Orbit", guikit::Icon::Refresh(), FigureTool::Orbit3D, "Drag to rotate 3D azimuth & elevation");

        if (guikit::Button(ui, {
            .icon = guikit::Icon::Plus(),
            .square = true,
            .tooltip = "Zoom In",
            .disabled = (active_axes == nullptr),
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            if (cb.on_step_zoom) cb.on_step_zoom(0.75);
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::Minus(),
            .square = true,
            .tooltip = "Zoom Out",
            .disabled = (active_axes == nullptr),
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            if (cb.on_step_zoom) cb.on_step_zoom(1.3333333);
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::ArrowLeft(),
            .square = true,
            .tooltip = "Previous View",
            .disabled = !can_back,
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            if (cb.on_history_back) cb.on_history_back();
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::ArrowRight(),
            .square = true,
            .tooltip = "Next View",
            .disabled = !can_forward,
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            if (cb.on_history_forward) cb.on_history_forward();
        }

        if (guikit::Button(ui, {
            .text = "Home",
            .tooltip = "Restore Auto Limits & Default View (Double-click plot)",
            .disabled = (active_axes == nullptr),
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            if (cb.on_restore_view) cb.on_restore_view();
        }

        tb.Separator();

        // ── 3. Grids, Legend, Colorbar & Colormap ───────────────────────────
        const bool grid_on = (active_axes != nullptr) && (active_axes->x_grid || active_axes->y_grid || active_axes->z_grid);
        const bool minor_on = (active_axes != nullptr) && active_axes->grid_minor;
        const bool leg_on = (active_axes != nullptr) && active_axes->legend_visible;
        const bool cb_on = (active_axes != nullptr) && active_axes->colorbar_visible;

        if (guikit::Button(ui, {
            .text = "Grid",
            .tooltip = "Toggle Major Grid",
            .disabled = (active_axes == nullptr),
            .size = guikit::UiSize::Xs,
            .style = grid_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
            .variant = grid_on ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            if (cb.on_set_grid) cb.on_set_grid(!grid_on, !grid_on ? minor_on : false);
        }

        if (guikit::Button(ui, {
            .text = "Minor",
            .tooltip = "Toggle Minor Grid",
            .disabled = (active_axes == nullptr),
            .size = guikit::UiSize::Xs,
            .style = minor_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
            .variant = minor_on ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            if (cb.on_set_grid) cb.on_set_grid(minor_on ? grid_on : true, !minor_on);
        }

        if (guikit::Button(ui, {
            .text = "Legend",
            .tooltip = "Toggle Legend",
            .disabled = (active_axes == nullptr),
            .size = guikit::UiSize::Xs,
            .style = leg_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
            .variant = leg_on ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            if (cb.on_toggle_legend) cb.on_toggle_legend();
        }

        if (guikit::Button(ui, {
            .icon = guikit::Icon::Heatmap(),
            .square = true,
            .tooltip = "Toggle Colorbar",
            .disabled = (active_axes == nullptr),
            .size = guikit::UiSize::Xs,
            .style = cb_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
            .variant = cb_on ? guikit::UiVariant::Primary : guikit::UiVariant::Default
        })) {
            if (cb.on_toggle_colorbar) cb.on_toggle_colorbar();
        }

        if (auto cmap_menu = guikit::MenuButton(ui, {
            .text = "Colormap",
            .disabled = (active_axes == nullptr),
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            constexpr keel::StringRef kMaps[] = {
                "parula", "turbo", "viridis", "jet", "hot", "cool", "gray", "bone", "copper", "hsv"
            };
            for (keel::usize i = 0u; i < 10u; ++i) {
                if (cmap_menu.Item(kMaps[i])) {
                    if (cb.on_select_colormap) cb.on_select_colormap(kMaps[i]);
                }
            }
        }

        tb.Separator();

        // ── 3. Clear & Export ───────────────────────────────────────────────
        if (guikit::Button(ui, {
            .icon = guikit::Icon::Trash(),
            .square = true,
            .tooltip = "Clear Figure (clf)",
            .disabled = (active_fig_id < 0),
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            if (cb.on_clear_figure) cb.on_clear_figure();
        }

        if (auto exp_menu = guikit::MenuButton(ui, {
            .text = "Export",
            .icon = guikit::Icon::Download(),
            .disabled = (active_fig_id < 0),
            .size = guikit::UiSize::Xs,
            .style = guikit::ButtonStyle::Ghost
        })) {
            if (exp_menu.Item("Export PNG Image (.png)...")) {
                if (cb.on_export) cb.on_export(FigureExportFormat::Png);
            }
            if (exp_menu.Item("Export Vector SVG (.svg)...")) {
                if (cb.on_export) cb.on_export(FigureExportFormat::Svg);
            }
            if (exp_menu.Item("Export PDF Document (.pdf)...")) {
                if (cb.on_export) cb.on_export(FigureExportFormat::Pdf);
            }
            if (exp_menu.Item("Export PostScript (.eps)...")) {
                if (cb.on_export) cb.on_export(FigureExportFormat::Eps);
            }
        }

        tb.Spacer();

        if (!session.isConnected()) {
            guikit::Tag(ui, "Disconnected", {
                .size = guikit::UiSize::Sm,
                .variant = guikit::UiVariant::Danger
            });
        }

        if (show_popout_button && active_fig_id > 0) {
            if (guikit::Button(ui, {
                .icon = guikit::Icon::ExternalLink(),
                .square = true,
                .tooltip = "Open Figure in separate window",
                .disabled = !session.isConnected(),
                .size = guikit::UiSize::Xs,
                .style = guikit::ButtonStyle::Ghost
            })) {
                if (cb.on_popout) cb.on_popout();
            }
        }

        // ── 4. Figure Switcher (flush right) ────────────────────────────────
        if (guikit::Button(ui, {
            .icon = guikit::Icon::Plus(),
            .square = true,
            .tooltip = "New Figure",
            .disabled = !session.isConnected(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Ghost
        })) {
            if (cb.on_new_figure) cb.on_new_figure();
        }

        if (show_fig_switcher && !figs.empty()) {
            keel::Array<guikit::SelectItem> items;
            items.reserve(figs.size());
            keel::usize sel_idx = 0u;
            for (keel::usize i = 0u; i < figs.size(); ++i) {
                if (figs[i].node_id == active_fig_id) {
                    sel_idx = i;
                }
                items.push_back(guikit::SelectItem{
                    .text = figs[i].display_title.as_ref()
                });
            }
            const guikit::Response sr = guikit::Select(ui, sel_idx, items.as_ref(), {
                .tooltip = "Switch active Figure",
                .size = guikit::UiSize::Sm,
                .width = 165.0f
            });
            if (sr.changed && sel_idx < figs.size() && cb.on_select_figure) {
                cb.on_select_figure(figs[sel_idx].node_id);
            }
        }
    }
}

} // namespace numkit::ide
