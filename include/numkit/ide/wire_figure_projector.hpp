#pragma once

// Zero-copy arena projector from NKIP Wire `FigureViewResponse` into `guikit::plot::FigureSceneView`.
// Pure GuiKit + NKIP header (no engine dependencies) shared by `EngineFigureHost` and CLI `exportapp`.

#include <guikit/plot/plot_types.hpp>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/ref.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide::wire_projector {

[[nodiscard]] constexpr guikit::Color toGuiColor(WireRgb c, keel::u8 a = 255u) noexcept {
    return guikit::Color(c.r, c.g, c.b, a);
}

[[nodiscard]] constexpr guikit::plot::ChartKind mapChartKind(WireChartKind k) noexcept {
    return keel::from_underlying<guikit::plot::ChartKind>(keel::to_underlying(k));
}

[[nodiscard]] constexpr guikit::plot::LineStyle mapLineStyle(WireLineStyle s) noexcept {
    return keel::from_underlying<guikit::plot::LineStyle>(keel::to_underlying(s));
}

[[nodiscard]] constexpr guikit::plot::ColorMode mapColorMode(WireColorMode m) noexcept {
    return keel::from_underlying<guikit::plot::ColorMode>(keel::to_underlying(m));
}

[[nodiscard]] inline keel::ArrayRef<keel::StringRef> projectStringRefs(
    keel::ArrayRef<keel::String> src,
    keel::Arena& arena
) {
    if (src.empty()) return {};
    auto dst = arena.alloc_slice<keel::StringRef>(src.size());
    for (keel::usize i = 0u; i < src.size(); ++i) {
        dst[i] = src[i].as_ref();
    }
    return keel::ArrayRef<keel::StringRef>(dst.data(), dst.size());
}

inline void projectUiNodesAndDialogs(
    const FigureViewResponse& wire,
    keel::Arena& arena,
    guikit::plot::FigureSceneView& out
) {
    out.isUiFigure = wire.is_ui_figure;
    out.hasWindowMouseCallbacks = wire.has_window_mouse_callbacks;
    if (!wire.ui_nodes.empty()) {
        auto uis = arena.alloc_slice<guikit::plot::UiNodeView>(wire.ui_nodes.size());
        for (keel::usize i = 0u; i < wire.ui_nodes.size(); ++i) {
            const WireUiNodeData& wu = wire.ui_nodes[i];
            guikit::plot::UiNodeView u;
            u.nodeId = wu.node_id;
            u.parentId = wu.parent_id;
            u.kind = keel::from_underlying<guikit::plot::UiWidgetKind>(wu.kind);
            u.visible = wu.visible;
            u.enabled = wu.enabled;
            u.editable = wu.editable;
            u.borderOn = wu.border_on;
            u.scrollable = wu.scrollable;
            u.multiselect = wu.multiselect;
            u.wordWrap = wu.word_wrap;
            u.boolVal = wu.bool_val;
            u.expanded = wu.expanded;
            u.checked = wu.checked;
            u.separatorBefore = wu.separator_before;
            u.fontBold = wu.font_bold;
            u.fontItalic = wu.font_italic;
            u.fontMonospace = wu.font_monospace;
            u.hasBgColor = wu.has_bg_color;
            u.hasFgColor = wu.has_fg_color;
            u.normalizedUnits = wu.normalized_units;
            u.hAlign = wu.halign;
            u.vAlign = wu.valign;
            u.orientation = wu.orientation;
            u.titlePosition = wu.title_position;

            u.posLeft = wu.pos_left;
            u.posBottom = wu.pos_bottom;
            u.posWidth = wu.pos_width;
            u.posHeight = wu.pos_height;

            u.gridRowStart = wu.grid_row_start;
            u.gridRowEnd = wu.grid_row_end;
            u.gridColStart = wu.grid_col_start;
            u.gridColEnd = wu.grid_col_end;
            u.rowSpacing = wu.row_spacing;
            u.colSpacing = wu.col_spacing;
            u.padLeft = wu.pad_left;
            u.padBottom = wu.pad_bottom;
            u.padRight = wu.pad_right;
            u.padTop = wu.pad_top;

            u.fontSize = wu.font_size;
            u.scalarVal = wu.scalar_val;
            u.scalarVal2 = wu.scalar_val2;
            u.minVal = wu.min_val;
            u.maxVal = wu.max_val;
            u.stepVal = wu.step_val;
            u.selectedIndex1 = wu.selected_index1;
            u.selectedNodeId = wu.selected_node_id;
            u.contextMenuId = wu.context_menu_id;

            u.bgColor = toGuiColor(wu.bg_color);
            u.fgColor = toGuiColor(wu.fg_color);

            u.text = wu.text.as_ref();
            u.title = wu.title.as_ref();
            u.placeholder = wu.placeholder.as_ref();
            u.tooltip = wu.tooltip.as_ref();
            u.valueFormat = wu.value_format.as_ref();
            u.url = wu.url.as_ref();
            u.accelerator = wu.accelerator.as_ref();

            if (!wu.row_tracks.empty()) {
                auto rt = arena.alloc_slice<guikit::plot::UiTrackView>(wu.row_tracks.size());
                for (keel::usize k = 0u; k < wu.row_tracks.size(); ++k) {
                    rt[k] = guikit::plot::UiTrackView{
                        keel::from_underlying<guikit::plot::UiTrackMode>(wu.row_tracks[k].mode),
                        wu.row_tracks[k].value
                    };
                }
                u.rowTracks = keel::ArrayRef<guikit::plot::UiTrackView>(rt.data(), rt.size());
            }
            if (!wu.col_tracks.empty()) {
                auto ct = arena.alloc_slice<guikit::plot::UiTrackView>(wu.col_tracks.size());
                for (keel::usize k = 0u; k < wu.col_tracks.size(); ++k) {
                    ct[k] = guikit::plot::UiTrackView{
                        keel::from_underlying<guikit::plot::UiTrackMode>(wu.col_tracks[k].mode),
                        wu.col_tracks[k].value
                    };
                }
                u.colTracks = keel::ArrayRef<guikit::plot::UiTrackView>(ct.data(), ct.size());
            }
            u.items = projectStringRefs(wu.items.as_ref(), arena);
            u.selectedIndices1 = wu.selected_indices1.as_ref();

            u.tableRows = wu.table_rows;
            u.tableCols = wu.table_cols;
            u.tableRowNumbered = wu.table_row_numbered;
            u.tableColumnSortable = wu.table_column_sortable;
            u.tableStriped = wu.table_striped;
            u.tableColNames = projectStringRefs(wu.table_col_names.as_ref(), arena);
            u.tableRowNames = projectStringRefs(wu.table_row_names.as_ref(), arena);
            u.tableColWidths = wu.table_col_widths.as_ref();
            u.tableColEditable = wu.table_col_editable.as_ref();
            u.tableCells = projectStringRefs(wu.table_cells.as_ref(), arena);

            u.imageWidth = wu.image_width;
            u.imageHeight = wu.image_height;
            u.imageScaleMethod = wu.image_scale_method;
            u.imageAbgrPixels = wu.image_abgr_pixels.as_ref();

            u.htmlSource = wu.html_source.as_ref();
            u.htmlDataJson = wu.html_data_json.as_ref();
            if (!wu.html_events.empty()) {
                auto hev = arena.alloc_slice<guikit::plot::UiHtmlEventView>(wu.html_events.size());
                for (keel::usize k = 0u; k < wu.html_events.size(); ++k) {
                    hev[k] = guikit::plot::UiHtmlEventView{
                        wu.html_events[k].seq,
                        wu.html_events[k].name.as_ref(),
                        wu.html_events[k].data_json.as_ref()
                    };
                }
                u.htmlEvents = keel::ArrayRef<guikit::plot::UiHtmlEventView>(hev.data(), hev.size());
            }

            uis[i] = u;
        }
        out.uiNodes = keel::ArrayRef<guikit::plot::UiNodeView>(uis.data(), uis.size());
    }

    if (!wire.ui_dialogs.empty()) {
        auto dlgs = arena.alloc_slice<guikit::plot::UiDialogView>(wire.ui_dialogs.size());
        for (keel::usize i = 0u; i < wire.ui_dialogs.size(); ++i) {
            const WireUiDialogData& wd = wire.ui_dialogs[i];
            guikit::plot::UiDialogView d;
            d.dialogId = wd.dialog_id;
            d.kind = keel::from_underlying<guikit::plot::UiDialogKind>(wd.kind);
            d.title = wd.title.as_ref();
            d.message = wd.message.as_ref();
            d.icon = wd.icon.as_ref();
            d.options = projectStringRefs(wd.options.as_ref(), arena);
            d.defaultOption = wd.default_option;
            d.cancelOption = wd.cancel_option;
            d.progressValue = wd.progress_value;
            d.indeterminate = wd.indeterminate;
            d.cancelable = wd.cancelable;
            d.cancelText = wd.cancel_text.as_ref();
            dlgs[i] = d;
        }
        out.uiDialogs = keel::ArrayRef<guikit::plot::UiDialogView>(dlgs.data(), dlgs.size());
    }
}

[[nodiscard]] inline guikit::plot::FigureSceneView projectWireFigure(
    const FigureViewResponse& wire,
    keel::Arena& arena
) {
    guikit::plot::FigureSceneView out;
    out.ok = wire.ok;
    out.errorMsg = wire.error_msg.as_ref();
    out.figNodeId = wire.fig_node_id;
    out.figNumber = wire.fig_number;
    out.currentAxesId = wire.current_axes_id;
    out.sceneGeneration = wire.scene_generation;
    out.figWidth = wire.fig_width;
    out.figHeight = wire.fig_height;
    out.bgColor = toGuiColor(wire.bg_color);
    out.name = wire.name.as_ref();
    out.displayTitle = wire.display_title.as_ref();
    out.superTitle = wire.super_title.as_ref();
    out.superTitleFontSize = wire.super_title_font_size;
    out.superTitleBold = wire.super_title_bold;
    out.superTitleVisible = wire.super_title_visible;
    out.canvasTheme = keel::from_underlying<guikit::plot::FigureCanvasTheme>(wire.canvas_theme);
    out.seriesPalette = keel::from_underlying<guikit::plot::SeriesPalette>(wire.series_palette);
    out.hasCustomSeriesPalette = wire.has_custom_series_palette;

    if (!wire.axes.empty()) {
        auto axOut = arena.alloc_slice<guikit::plot::AxesSceneView>(wire.axes.size());
        for (keel::usize i = 0u; i < wire.axes.size(); ++i) {
            const WireAxesData& wa = wire.axes[i];
            guikit::plot::AxesSceneView ax;
            ax.nodeId = wa.node_id;
            ax.isHeatmap = wa.is_heatmap;
            ax.polar = wa.polar;
            ax.is3D = wa.is_3d;
            ax.has3DContent = wa.has_3d_content;
            ax.visible = wa.visible;
            ax.boxOn = wa.box_on;
            ax.xGrid = wa.x_grid;
            ax.yGrid = wa.y_grid;
            ax.zGrid = wa.z_grid;
            ax.gridMinor = wa.grid_minor;
            ax.xMinorGrid = wa.x_minor_grid;
            ax.yMinorGrid = wa.y_minor_grid;
            ax.zMinorGrid = wa.z_minor_grid;
            ax.gridLineStyle = mapLineStyle(wa.grid_line_style);
            ax.minorGridLineStyle = mapLineStyle(wa.minor_grid_line_style);
            ax.gridAlpha = wa.grid_alpha;
            ax.aspectPreset = keel::from_underlying<guikit::plot::AxesAspectPreset>(wa.aspect_preset);
            ax.tightLimits = wa.tight_limits;
            ax.titleVisible = wa.title_visible;
            ax.xLabelVisible = wa.xlabel_visible;
            ax.yLabelVisible = wa.ylabel_visible;
            ax.y2LabelVisible = wa.y2label_visible;
            ax.zLabelVisible = wa.zlabel_visible;
            ax.colormapReversed = wa.colormap_reversed;
            ax.climAuto = wa.clim_auto;
            ax.xLog = wa.x_log;
            ax.yLog = wa.y_log;
            ax.y2Log = wa.y2_log;
            ax.zLog = wa.z_log;
            ax.xReverse = wa.x_reverse;
            ax.yReverse = wa.y_reverse;
            ax.zReverse = wa.z_reverse;
            ax.yyEnabled = wa.yy_enabled;
            ax.hasYLeftColor = wa.has_y_left_color;
            ax.hasYRightColor = wa.has_y_right_color;
            ax.hasDataAspect = wa.has_data_aspect;
            ax.hasPba = wa.has_pba;
            ax.thetaClockwise = wa.theta_clockwise;
            ax.colorbarVisible = wa.colorbar_visible;
            ax.legendVisible = wa.legend_visible;
            ax.legendBoxOn = wa.legend_box_on;
            ax.fontBold = wa.font_bold;
            ax.fontItalic = wa.font_italic;
            ax.cellLabelVisible = wa.cell_label_visible;
            ax.linkX = wa.link_x;
            ax.linkY = wa.link_y;
            ax.linkGroupId = wa.link_group_id;

            ax.hasExplicitXLim = true;
            ax.hasExplicitYLim = true;
            ax.hasExplicitY2Lim = true;
            ax.hasExplicitZLim = true;
            ax.hasExplicitRLim = true;
            ax.hasExplicitCLim = true;

            ax.posLeft = wa.pos_left;
            ax.posBottom = wa.pos_bottom;
            ax.posWidth = wa.pos_width;
            ax.posHeight = wa.pos_height;
            ax.posIsOuterSlot = wa.pos_is_outer_slot;
            ax.xLo = wa.x_lo; ax.xHi = wa.x_hi;
            ax.yLo = wa.y_lo; ax.yHi = wa.y_hi;
            ax.y2Lo = wa.y2_lo; ax.y2Hi = wa.y2_hi;
            ax.zLo = wa.z_lo; ax.zHi = wa.z_hi;
            ax.rLo = wa.r_lo; ax.rHi = wa.r_hi;
            ax.cLo = wa.c_lo; ax.cHi = wa.c_hi;
            ax.autoXLo = wa.auto_x_lo; ax.autoXHi = wa.auto_x_hi;
            ax.autoYLo = wa.auto_y_lo; ax.autoYHi = wa.auto_y_hi;
            ax.autoY2Lo = wa.auto_y2_lo; ax.autoY2Hi = wa.auto_y2_hi;
            ax.autoZLo = wa.auto_z_lo; ax.autoZHi = wa.auto_z_hi;
            ax.autoRLo = wa.auto_r_lo; ax.autoRHi = wa.auto_r_hi;
            ax.darX = wa.dar_x; ax.darY = wa.dar_y; ax.darZ = wa.dar_z;
            ax.pbaX = wa.pba_x; ax.pbaY = wa.pba_y; ax.pbaZ = wa.pba_z;
            ax.viewAz = wa.view_az;
            ax.viewEl = wa.view_el;
            ax.rAxisDeg = wa.r_axis_deg;
            ax.hasExplicitCamera = wa.has_explicit_camera;
            ax.clip3D = wa.clip_3d;
            ax.perspective = wa.perspective;
            for (keel::usize k = 0u; k < 3u; ++k) {
                ax.camPos[k] = wa.cam_pos[k];
                ax.camTarget[k] = wa.cam_target[k];
                ax.camUp[k] = wa.cam_up[k];
            }
            ax.camViewAngle = wa.cam_va;
            ax.yLeftColor = toGuiColor(wa.y_left_color);
            ax.yRightColor = toGuiColor(wa.y_right_color);
            ax.fontSize = wa.font_size;
            ax.lineWidth = wa.line_width;
            ax.xTickRot = wa.x_tick_rot;
            ax.yTickRot = wa.y_tick_rot;

            ax.title = wa.title.as_ref();
            ax.subtitle = wa.subtitle.as_ref();
            ax.xLabel = wa.xlabel.as_ref();
            ax.yLabel = wa.ylabel.as_ref();
            ax.yLabel2 = wa.ylabel2.as_ref();
            ax.zLabel = wa.zlabel.as_ref();
            ax.thetaZeroLoc = wa.theta_zero_loc.as_ref();
            ax.colormapName = wa.colormap_name.as_ref();
            ax.colorbarLocation = wa.colorbar_location.as_ref();
            ax.colorbarLabel = wa.colorbar_label.as_ref();
            ax.legendLocation = wa.legend_location.as_ref();

            ax.xTicks = wa.x_ticks.as_ref();
            ax.yTicks = wa.y_ticks.as_ref();
            ax.zTicks = wa.z_ticks.as_ref();
            ax.rTicks = wa.r_ticks.as_ref();
            ax.thetaTicks = wa.theta_ticks.as_ref();
            ax.xTickLabels = projectStringRefs(wa.x_tick_labels.as_ref(), arena);
            ax.yTickLabels = projectStringRefs(wa.y_tick_labels.as_ref(), arena);
            ax.zTickLabels = projectStringRefs(wa.z_tick_labels.as_ref(), arena);
            ax.thetaTickLabels = projectStringRefs(wa.theta_tick_labels.as_ref(), arena);

            if (!wa.colormap_lut.empty()) {
                auto lut = arena.alloc_slice<guikit::Color>(wa.colormap_lut.size());
                for (keel::usize k = 0u; k < wa.colormap_lut.size(); ++k) {
                    lut[k] = toGuiColor(wa.colormap_lut[k]);
                }
                ax.colormapLut = keel::ArrayRef<guikit::Color>(lut.data(), lut.size());
            }
            if (!wa.lights.empty()) {
                auto lts = arena.alloc_slice<guikit::plot::Light3DView>(wa.lights.size());
                for (keel::usize k = 0u; k < wa.lights.size(); ++k) {
                    const WireLight3D& wl = wa.lights[k];
                    guikit::plot::Light3DView lv;
                    lv.dir[0] = wl.dir_x; lv.dir[1] = wl.dir_y; lv.dir[2] = wl.dir_z;
                    lv.color[0] = wl.r; lv.color[1] = wl.g; lv.color[2] = wl.b;
                    lv.infinite = wl.infinite;
                    lts[k] = lv;
                }
                ax.lights = keel::ArrayRef<guikit::plot::Light3DView>(lts.data(), lts.size());
            }

            if (!wa.legend_entries.empty()) {
                auto leg = arena.alloc_slice<guikit::plot::LegendEntryView>(wa.legend_entries.size());
                for (keel::usize k = 0u; k < wa.legend_entries.size(); ++k) {
                    const WireLegendEntry& wl = wa.legend_entries[k];
                    guikit::plot::LegendEntryView le;
                    le.seriesNodeId = wl.series_node_id;
                    le.seriesVisible = wl.series_visible;
                    le.isPatch = wl.is_patch;
                    le.color = toGuiColor(wl.color);
                    le.faceColor = toGuiColor(wl.face_color);
                    le.faceMode = mapColorMode(wl.face_mode);
                    le.lineStyle = mapLineStyle(wl.line_style);
                    le.lineWidth = wl.line_width;
                    le.marker = wl.marker.as_ref();
                    le.label = wl.label.as_ref();
                    leg[k] = le;
                }
                ax.legendEntries = keel::ArrayRef<guikit::plot::LegendEntryView>(leg.data(), leg.size());
            }

            if (!wa.series.empty()) {
                auto ser = arena.alloc_slice<guikit::plot::SeriesSceneView>(wa.series.size());
                for (keel::usize j = 0u; j < wa.series.size(); ++j) {
                    const WireSeriesData& ws = wa.series[j];
                    guikit::plot::SeriesSceneView s;
                    s.nodeId = ws.node_id;
                    s.seriesIndex = ws.series_index;
                    s.kind = mapChartKind(ws.kind);
                    s.visible = ws.visible;
                    s.handleVisible = ws.handle_visible;
                    s.rightYAxis = ws.right_y_axis;
                    s.is3D = ws.is_3d;
                    s.isPreDecimated = ws.decimated;
                    s.contourFilled = ws.contour_filled;
                    s.contourAtZMin = ws.contour_at_zmin;
                    s.barStacked = ws.bar_stacked;
                    s.barHorizontal = ws.bar_horizontal;
                    s.quiverAutoscale = ws.quiver_autoscale;
                    s.fontBold = ws.font_bold;
                    s.fontItalic = ws.font_italic;
                    s.textClip = ws.text_clip;
                    s.textBox = ws.text_box;
                    s.halign = ws.halign;
                    s.valign = ws.valign;
                    s.cdataCols = ws.cdata_cols;
                    s.rawPointCount = ws.raw_point_count;
                    s.gridRows = ws.grid_rows;
                    s.gridCols = ws.grid_cols;
                    s.imageRows = ws.image_rows;
                    s.imageCols = ws.image_cols;
                    s.label = ws.label.as_ref();
                    s.marker = ws.marker.as_ref();

                    s.x = ws.x.as_ref();
                    s.y = ws.y.as_ref();
                    s.z = ws.z.as_ref();
                    s.aux1 = ws.aux1.as_ref();
                    s.aux2 = ws.aux2.as_ref();
                    s.sizes = ws.sizes.as_ref();
                    s.cdata = ws.cdata.as_ref();
                    s.imagePixels = ws.image_pixels.as_ref();

                    if (!ws.boxes.empty()) {
                        auto boxes = arena.alloc_slice<guikit::plot::BoxSummaryView>(ws.boxes.size());
                        for (keel::usize b = 0u; b < ws.boxes.size(); ++b) {
                            const WireBoxSummary& wb = ws.boxes[b];
                            boxes[b] = guikit::plot::BoxSummaryView{
                                wb.x_pos, wb.box_width, wb.q1, wb.median, wb.q3,
                                wb.whisker_lo, wb.whisker_hi, wb.outliers.as_ref()
                            };
                        }
                        s.boxes = keel::ArrayRef<guikit::plot::BoxSummaryView>(boxes.data(), boxes.size());
                    }

                    s.color = toGuiColor(ws.color);
                    s.faceColor = toGuiColor(ws.face_color);
                    s.edgeColor = toGuiColor(ws.edge_color);
                    s.markerFaceColor = toGuiColor(ws.marker_face_color);
                    s.markerEdgeColor = toGuiColor(ws.marker_edge_color);
                    s.faceMode = mapColorMode(ws.face_mode);
                    s.edgeMode = mapColorMode(ws.edge_mode);
                    s.markerFaceMode = mapColorMode(ws.marker_face_mode);
                    s.markerEdgeMode = mapColorMode(ws.marker_edge_mode);
                    s.lineStyle = mapLineStyle(ws.line_style);
                    s.lineWidth = ws.line_width;
                    s.markerSize = ws.marker_size;
                    s.faceAlpha = ws.face_alpha;
                    s.barWidth = ws.bar_width;
                    s.baseValue = ws.base_value;
                    s.quiverScale = ws.quiver_scale;
                    s.cMin = ws.c_min;
                    s.cMax = ws.c_max;
                    s.fontSize = ws.font_size;
                    s.textRotation = ws.text_rotation;
                    s.textMargin = ws.text_margin;
                    s.faceLightingNone = ws.face_lighting_none;
                    s.faceLightingGouraud = ws.face_lighting_gouraud;
                    s.ambientStrength = ws.ambient_strength;
                    s.diffuseStrength = ws.diffuse_strength;
                    s.specularStrength = ws.specular_strength;
                    s.specularExponent = ws.specular_exponent;
                    ser[j] = s;
                }
                ax.series = keel::ArrayRef<guikit::plot::SeriesSceneView>(ser.data(), ser.size());
            }
            axOut[i] = ax;
        }
        out.axes = keel::ArrayRef<guikit::plot::AxesSceneView>(axOut.data(), axOut.size());
    }

    if (!wire.annotations.empty()) {
        auto ann = arena.alloc_slice<guikit::plot::AnnotationSceneView>(wire.annotations.size());
        for (keel::usize i = 0u; i < wire.annotations.size(); ++i) {
            const WireAnnotationData& wn = wire.annotations[i];
            ann[i] = guikit::plot::AnnotationSceneView{
                wn.node_id, wn.shape_type.as_ref(), wn.x1, wn.y1, wn.x2, wn.y2,
                wn.text.as_ref(), toGuiColor(wn.color), toGuiColor(wn.face_color),
                wn.has_face_color, wn.has_edge, wn.halign, wn.valign,
                wn.font_size, wn.font_bold, wn.font_italic
            };
        }
        out.annotations = keel::ArrayRef<guikit::plot::AnnotationSceneView>(ann.data(), ann.size());
    }

    projectUiNodesAndDialogs(wire, arena, out);
    return out;
}

} // namespace numkit::ide::wire_projector
