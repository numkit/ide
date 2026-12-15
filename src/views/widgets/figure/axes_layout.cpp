#include <numkit/ide/views/widgets/figure/axes_layout.hpp>

#include <keel/math.h>

namespace numkit::ide {

void AxesLayout::computeFigureLayout(
    const FigureViewResponse& fig,
    keel::ArrayRef<AxesInteractiveState> interactive_states,
    guikit::Rect canvas_bounds,
    guikit::ICanvas* canvas,
    guikit::Rect& out_super_title_rect,
    keel::Array<ResolvedAxesBox>& out_boxes,
    keel::i32 focused_axes_id
) {
    out_boxes.clear();
    out_super_title_rect = {};

    const keel::usize n_axes = fig.axes.size();
    bool single_focus = false;
    if (focused_axes_id >= 0 && n_axes > 1u) {
        for (keel::usize i = 0u; i < n_axes; ++i) {
            if (fig.axes[i].node_id == focused_axes_id) {
                single_focus = true;
                break;
            }
        }
    }

    guikit::Rect work = canvas_bounds;
    if (!single_focus && !fig.super_title.empty()) {
        const keel::f32 st_h = keel::max(26.0f, fig.super_title_font_size * 1.9f);
        out_super_title_rect = guikit::Rect(work.x, work.y + 2.0f, work.w, st_h);
        work.y += st_h * 0.55f;
        work.h = keel::max(40.0f, work.h - st_h * 0.55f);
    }

    out_boxes.reserve(n_axes);

    for (keel::usize i = 0u; i < n_axes; ++i) {
        const WireAxesData& ax = fig.axes[i];
        ResolvedAxesBox box;
        box.axes_node_id = ax.node_id;

        if (single_focus && ax.node_id != focused_axes_id) {
            out_boxes.push_back(box);
            continue;
        }

        // MATLAB normalized Position [left, bottom, width, height] has origin at bottom-left!
        // When a single subplot is focused from a multi-subplot figure, expand it across the full single-axes box.
        const keel::f64 norm_left = single_focus ? 0.13 : ax.pos_left;
        const keel::f64 norm_bottom = single_focus ? 0.11 : ax.pos_bottom;
        const keel::f64 norm_width = single_focus ? 0.775 : ax.pos_width;
        const keel::f64 norm_height = single_focus ? 0.815 : ax.pos_height;

        const keel::f32 px_left = work.x + keel::as<keel::f32>(norm_left) * work.w;
        const keel::f32 px_w = keel::max(24.0f, keel::as<keel::f32>(norm_width) * work.w);
        const keel::f32 px_h = keel::max(24.0f, keel::as<keel::f32>(norm_height) * work.h);
        const keel::f32 px_top = work.y + work.h - keel::as<keel::f32>(norm_bottom + norm_height) * work.h;

        // Clamp inside canvas with comfortable label margins when single-axes or focused-subplot Position is used
        guikit::Rect plot_r(px_left, px_top, px_w, px_h);
        const keel::f32 min_left_pad = ax.ylabel.empty() ? 46.0f : 62.0f;
        const keel::f32 min_right_pad = ax.yy_enabled ? (ax.ylabel2.empty() ? 46.0f : 62.0f) : 20.0f;
        const keel::f32 min_top_pad = (!ax.title.empty() || !ax.subtitle.empty()) ? 34.0f : 16.0f;
        const keel::f32 min_bot_pad = ax.xlabel.empty() ? 32.0f : 48.0f;

        if (n_axes == 1u || single_focus) {
            const keel::f32 target_l = keel::max(plot_r.x, work.x + min_left_pad);
            const keel::f32 target_r = keel::min(plot_r.Right(), work.Right() - min_right_pad);
            const keel::f32 target_t = keel::max(plot_r.y, work.y + min_top_pad);
            const keel::f32 target_b = keel::min(plot_r.Bottom(), work.Bottom() - min_bot_pad);
            if (target_r - target_l > 48.0f && target_b - target_t > 48.0f) {
                plot_r = guikit::Rect(target_l, target_t, target_r - target_l, target_b - target_t);
            }
        }
        box.outer_rect = plot_r;

        // Carve outside ColorBar if visible
        if (ax.colorbar_visible) {
            box.has_colorbar = true;
            const keel::StringRef loc = ax.colorbar_location.as_ref();
            const keel::f32 bar_thick = 16.0f;
            const keel::f32 label_extra = ax.colorbar_label.empty() ? 38.0f : 54.0f;
            if (loc == "northoutside" || loc == "southoutside") {
                box.colorbar_horizontal = true;
                const keel::f32 reserve = bar_thick + 28.0f;
                if (plot_r.h > reserve + 48.0f) {
                    if (loc == "northoutside") {
                        box.colorbar_rect = guikit::Rect(plot_r.x, plot_r.y + 4.0f, plot_r.w, bar_thick);
                        plot_r.y += reserve;
                        plot_r.h -= reserve;
                    } else {
                        plot_r.h -= reserve;
                        box.colorbar_rect = guikit::Rect(plot_r.x, plot_r.Bottom() + 22.0f, plot_r.w, bar_thick);
                    }
                } else {
                    box.has_colorbar = false;
                }
            } else {
                box.colorbar_horizontal = false;
                const keel::f32 reserve = bar_thick + label_extra;
                if (plot_r.w > reserve + 48.0f) {
                    if (loc == "westoutside") {
                        box.colorbar_rect = guikit::Rect(plot_r.x + 6.0f, plot_r.y, bar_thick, plot_r.h);
                        plot_r.x += reserve;
                        plot_r.w -= reserve;
                    } else {
                        plot_r.w -= reserve;
                        box.colorbar_rect = guikit::Rect(plot_r.Right() + 12.0f, plot_r.y, bar_thick, plot_r.h);
                    }
                } else {
                    box.has_colorbar = false;
                }
            }
        }

        // Apply PlotBoxAspectRatio or 2D DataAspectRatio (`axis equal` / `axis image`)
        keel::f64 x_lo = ax.x_lo;
        keel::f64 x_hi = ax.x_hi;
        keel::f64 y_lo = ax.y_lo;
        keel::f64 y_hi = ax.y_hi;
        for (keel::usize s = 0u; s < interactive_states.size(); ++s) {
            if (interactive_states[s].axes_node_id == ax.node_id && interactive_states[s].has_local_limits) {
                x_lo = interactive_states[s].x_lo;
                x_hi = interactive_states[s].x_hi;
                y_lo = interactive_states[s].y_lo;
                y_hi = interactive_states[s].y_hi;
                break;
            }
        }

        if (ax.polar) {
            const keel::f32 side = keel::min(plot_r.w, plot_r.h);
            plot_r = guikit::Rect(
                plot_r.x + (plot_r.w - side) * 0.5f,
                plot_r.y + (plot_r.h - side) * 0.5f,
                side,
                side
            );
        } else if (!ax.is_3d && ax.has_data_aspect && (x_hi > x_lo) && (y_hi > y_lo) && ax.dar_x > 0.0 && ax.dar_y > 0.0) {
            const keel::f64 desired_ratio = ((x_hi - x_lo) / ax.dar_x) / ((y_hi - y_lo) / ax.dar_y);
            if (keel::is_finite(desired_ratio) && desired_ratio > 1e-4 && desired_ratio < 1e4) {
                const keel::f32 cur_ratio = plot_r.w / keel::max(1.0f, plot_r.h);
                const keel::f32 r = keel::as<keel::f32>(desired_ratio);
                if (cur_ratio > r) {
                    const keel::f32 nw = plot_r.h * r;
                    plot_r.x += (plot_r.w - nw) * 0.5f;
                    plot_r.w = nw;
                } else {
                    const keel::f32 nh = plot_r.w / r;
                    plot_r.y += (plot_r.h - nh) * 0.5f;
                    plot_r.h = nh;
                }
            }
        } else if (!ax.is_3d && ax.has_pba && ax.pba_x > 0.0 && ax.pba_y > 0.0) {
            const keel::f32 r = keel::as<keel::f32>(ax.pba_x / ax.pba_y);
            const keel::f32 cur_ratio = plot_r.w / keel::max(1.0f, plot_r.h);
            if (cur_ratio > r) {
                const keel::f32 nw = plot_r.h * r;
                plot_r.x += (plot_r.w - nw) * 0.5f;
                plot_r.w = nw;
            } else {
                const keel::f32 nh = plot_r.w / r;
                plot_r.y += (plot_r.h - nh) * 0.5f;
                plot_r.h = nh;
            }
        }

        // Snap plot_rect to integer pixels for razor-sharp axes borders & grid lines
        box.plot_rect = guikit::Rect(
            keel::round(plot_r.x),
            keel::round(plot_r.y),
            keel::max(16.0f, keel::round(plot_r.w)),
            keel::max(16.0f, keel::round(plot_r.h))
        );

        // Compute Legend box inside/beside plot_rect
        if (ax.legend_visible && !ax.legend_entries.empty()) {
            const keel::f32 fs = keel::max(10.0f, ax.font_size * 1.05f);
            const keel::f32 row_h = keel::ceil(fs * 1.55f);
            keel::f32 max_txt_w = 48.0f;
            for (keel::usize k = 0u; k < ax.legend_entries.size(); ++k) {
                const keel::StringRef lbl = ax.legend_entries[k].label.as_ref();
                const keel::f32 tw = (canvas != nullptr)
                    ? canvas->MeasureText(lbl, fs).x
                    : (keel::as<keel::f32>(lbl.size()) * fs * 0.58f);
                max_txt_w = keel::max(max_txt_w, tw);
            }
            const keel::f32 leg_w = keel::min(box.plot_rect.w * 0.7f, max_txt_w + 42.0f);
            const keel::f32 leg_h = keel::min(
                box.plot_rect.h * 0.85f,
                keel::as<keel::f32>(ax.legend_entries.size()) * row_h + 10.0f
            );
            const keel::f32 pad = 8.0f;
            const keel::StringRef loc = ax.legend_location.as_ref();

            keel::f32 lx = box.plot_rect.Right() - leg_w - pad;
            keel::f32 ly = box.plot_rect.y + pad;
            if (loc.contains("west")) {
                lx = box.plot_rect.x + pad;
            } else if (!loc.contains("east")) {
                lx = box.plot_rect.x + (box.plot_rect.w - leg_w) * 0.5f;
            }
            if (loc.contains("south")) {
                ly = box.plot_rect.Bottom() - leg_h - pad;
            } else if (!loc.contains("north")) {
                ly = box.plot_rect.y + (box.plot_rect.h - leg_h) * 0.5f;
            }
            box.has_legend = true;
            box.legend_rect = guikit::Rect(keel::round(lx), keel::round(ly), keel::round(leg_w), keel::round(leg_h));
        }

        out_boxes.push_back(box);
    }
}

} // namespace numkit::ide
