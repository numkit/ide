#include <numkit/ide/views/panels/nk_ui_preview_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/tab_bar.hpp>
#include <guikit/controls/checkbox.hpp>
#include <guikit/controls/slider.hpp>
#include <guikit/controls/switch.hpp>
#include <guikit/display/canvas_widget.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/fields/select.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/scroll_area.hpp>
#include <guikit/layout/split_view.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/overlays/toast.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/math.h>

namespace numkit::ide {

namespace {

[[nodiscard]] guikit::UiVariant mapNkVariant(keel::StringRef name) noexcept {
    if (name == "Primary") return guikit::UiVariant::Primary;
    if (name == "Success") return guikit::UiVariant::Success;
    if (name == "Warning") return guikit::UiVariant::Warning;
    if (name == "Danger") return guikit::UiVariant::Danger;
    if (name == "Info") return guikit::UiVariant::Info;
    return guikit::UiVariant::Default;
}

[[nodiscard]] guikit::Icon mapNkIcon(keel::StringRef name) noexcept {
    if (name == "Flash") return guikit::Icon::Flash();
    if (name == "Play") return guikit::Icon::Play();
    if (name == "Pause") return guikit::Icon::Pause();
    if (name == "Stop") return guikit::Icon::Stop();
    if (name == "Check") return guikit::Icon::Check();
    if (name == "Close") return guikit::Icon::Close();
    if (name == "Plus") return guikit::Icon::Plus();
    if (name == "Minus") return guikit::Icon::Minus();
    if (name == "Refresh") return guikit::Icon::Refresh();
    if (name == "Settings") return guikit::Icon::Settings();
    if (name == "Search") return guikit::Icon::Search();
    if (name == "Save") return guikit::Icon::Save();
    if (name == "Copy") return guikit::Icon::Copy();
    if (name == "Edit") return guikit::Icon::Edit();
    if (name == "Trash") return guikit::Icon::Trash();
    if (name == "Info") return guikit::Icon::Info();
    if (name == "Warning") return guikit::Icon::Warning();
    if (name == "Error") return guikit::Icon::Error();
    if (name == "LineChart") return guikit::Icon::LineChart();
    return guikit::Icon{};
}

[[nodiscard]] guikit::HeadingLevel mapNkHeadingLevel(keel::i64 lvl) noexcept {
    if (lvl <= 1) return guikit::HeadingLevel::H1;
    if (lvl == 2) return guikit::HeadingLevel::H2;
    if (lvl == 3) return guikit::HeadingLevel::H3;
    if (lvl == 4) return guikit::HeadingLevel::H4;
    if (lvl == 5) return guikit::HeadingLevel::H5;
    return guikit::HeadingLevel::H6;
}

[[nodiscard]] guikit::Color nkColorFromRgba(keel::u32 rgba) noexcept {
    return guikit::Color::Hex(rgba, true);
}

[[nodiscard]] keel::usize findMatchingScopeEnd(
    keel::ArrayRef<WireNkUiCmd> cmds,
    keel::usize open_idx
) noexcept {
    keel::usize depth = 1u;
    for (keel::usize i = open_idx + 1u; i < cmds.size(); ++i) {
        const NkUiCmdKind k = cmds[i].kind;
        if (k == NkUiCmdKind::CardBegin || k == NkUiCmdKind::RowBegin ||
            k == NkUiCmdKind::ColumnBegin || k == NkUiCmdKind::SplitViewBegin ||
            k == NkUiCmdKind::TabBarBegin || k == NkUiCmdKind::TabBegin ||
            k == NkUiCmdKind::ModalBegin || k == NkUiCmdKind::ScrollAreaBegin ||
            k == NkUiCmdKind::CanvasWidget) {
            ++depth;
        } else if (k == NkUiCmdKind::ScopeEnd) {
            --depth;
            if (depth == 0u) {
                return i;
            }
        }
    }
    return cmds.size();
}

struct PreviewCanvasThunk {
    const NkUiPreviewPanel* panel = nullptr;
    keel::usize slice_idx = 0u;

    void operator()(
        guikit::ICanvas& canvas,
        guikit::Rect bounds,
        const guikit::Response&,
        const guikit::UiTheme&
    ) const {
        if (panel != nullptr) {
            panel->invokeCanvasSlice(slice_idx, canvas, bounds);
        }
    }
};

static_assert(
    keel::IsTriviallyDestructible<PreviewCanvasThunk>,
    "PreviewCanvasThunk must be trivially destructible"
);

} // namespace

void NkUiPreviewPanel::invokeCanvasSlice(
    keel::usize slice_idx,
    guikit::ICanvas& canvas,
    guikit::Rect bounds
) const {
    if (slice_idx >= m_frameCanvasSlices.size()) {
        return;
    }
    const CanvasSlice& sl = m_frameCanvasSlices[slice_idx];
    const keel::f32 sx = (sl.virt_w > 0.0) ? (bounds.w / keel::as<keel::f32>(sl.virt_w)) : 1.0f;
    const keel::f32 sy = (sl.virt_h > 0.0) ? (bounds.h / keel::as<keel::f32>(sl.virt_h)) : 1.0f;
    for (keel::usize i = sl.begin; i < sl.end && i < m_activeCmds.size(); ++i) {
        const WireNkUiCmd& c = m_activeCmds[i];
        const guikit::Rect r{
            bounds.x + keel::as<keel::f32>(c.f0) * sx,
            bounds.y + keel::as<keel::f32>(c.f1) * sy,
            keel::as<keel::f32>(c.f2) * sx,
            keel::as<keel::f32>(c.f3) * sy
        };
        if (c.kind == NkUiCmdKind::CanvasFillRect) {
            canvas.DrawRect(r, nkColorFromRgba(c.rgba));
        } else if (c.kind == NkUiCmdKind::CanvasFillRoundedRect) {
            canvas.DrawRoundRect(r, keel::as<keel::f32>(c.f4), nkColorFromRgba(c.rgba));
        } else if (c.kind == NkUiCmdKind::CanvasStrokePolyline) {
            if (r.w <= 1.0f || r.h <= 1.0f) {
                continue;
            }
            canvas.PushClip(r);
            if (c.i0 > 0) {
                const guikit::Color grid_col = guikit::Color::Rgba(148u, 163u, 184u, 36u);
                const keel::i64 divs = keel::min<keel::i64>(c.i0, 64);
                for (keel::i64 d = 1; d < divs; ++d) {
                    const keel::f32 t = keel::as<keel::f32>(d) / keel::as<keel::f32>(divs);
                    canvas.DrawLine({r.x + t * r.w, r.y}, {r.x + t * r.w, r.y + r.h}, grid_col, 1.0f);
                    canvas.DrawLine({r.x, r.y + t * r.h}, {r.x + r.w, r.y + t * r.h}, grid_col, 1.0f);
                }
            }
            const keel::usize n = c.samples.size();
            const keel::f64 min_y = c.f4;
            const keel::f64 max_y = c.f5;
            const keel::f64 span_y = (max_y > min_y) ? (max_y - min_y) : 1.0;
            if (n >= 2u) {
                guikit::VectorPath path;
                path.Reserve(n, n);
                for (keel::usize k = 0u; k < n; ++k) {
                    const keel::f32 fx = r.x + (keel::as<keel::f32>(k) / keel::as<keel::f32>(n - 1u)) * r.w;
                    const keel::f64 ny = keel::clamp((c.samples[k] - min_y) / span_y, 0.0, 1.0);
                    const keel::f32 fy = r.y + keel::as<keel::f32>(1.0 - ny) * r.h;
                    if (k == 0u) path.MoveTo({fx, fy});
                    else path.LineTo({fx, fy});
                }
                const keel::f32 lw = (c.i1 > 0)
                    ? keel::max(0.5f, keel::as<keel::f32>(c.i1) / 1000.0f)
                    : 1.5f;
                guikit::PathPaint paint;
                paint.strokeColor = nkColorFromRgba(c.rgba);
                paint.strokeWidthPx = lw;
                paint.renderStroke = true;
                canvas.DrawPath(path, paint);
            }
            canvas.PopClip();
        } else if (c.kind == NkUiCmdKind::CanvasDrawText) {
            keel::f32 ax = 0.0f;
            if (c.s1 == "center") ax = 0.5f;
            else if (c.s1 == "right") ax = 1.0f;
            canvas.DrawDefaultTextBox(
                c.s0.as_ref(),
                r,
                keel::as<keel::f32>(c.f4),
                nkColorFromRgba(c.rgba),
                ax,
                0.5f
            );
        }
    }
}

void NkUiPreviewPanel::renderCmdRange(
    guikit::Context& ui,
    EngineSession& session,
    keel::ArrayRef<WireNkUiCmd> cmds,
    keel::usize& io_idx
) {
    while (io_idx < cmds.size()) {
        const WireNkUiCmd& c = cmds[io_idx];
        if (c.kind == NkUiCmdKind::ScopeEnd) {
            ++io_idx;
            return;
        }
        auto scope_id = ui.IdScope(c.site_id);
        switch (c.kind) {
            case NkUiCmdKind::CardBegin: {
                guikit::CardOptions co{};
                if (c.f0 >= 0.0) co.gap = keel::as<keel::f32>(c.f0);
                if (c.f1 >= 0.0) co.padding = guikit::Padding::All(keel::as<keel::f32>(c.f1));
                if (c.f2 >= 0.0) co.width = keel::as<keel::f32>(c.f2);
                if (c.f3 >= 0.0) co.height = keel::as<keel::f32>(c.f3);
                if (c.f4 >= 0.0) co.maxHeight = keel::as<keel::f32>(c.f4);
                if (c.b0) {
                    co.border.width = keel::as<keel::f32>(c.f5);
                    co.border.radius = keel::as<keel::f32>(c.i0) / 100.0f;
                }
                const keel::usize end_idx = findMatchingScopeEnd(cmds, io_idx);
                ++io_idx;
                if (auto sc = guikit::Card(ui, co)) {
                    renderCmdRange(ui, session, cmds, io_idx);
                } else {
                    io_idx = (end_idx < cmds.size()) ? (end_idx + 1u) : cmds.size();
                }
                break;
            }
            case NkUiCmdKind::RowBegin: {
                guikit::RowOptions ro{};
                if (c.f0 >= 0.0) ro.gap = keel::as<keel::f32>(c.f0);
                if (c.f1 >= 0.0) ro.padding = guikit::Padding::All(keel::as<keel::f32>(c.f1));
                if (c.f2 >= 0.0) ro.width = keel::as<keel::f32>(c.f2);
                if (c.f3 >= 0.0) ro.height = keel::as<keel::f32>(c.f3);
                const keel::usize end_idx = findMatchingScopeEnd(cmds, io_idx);
                ++io_idx;
                if (auto sc = guikit::Row(ui, ro)) {
                    renderCmdRange(ui, session, cmds, io_idx);
                } else {
                    io_idx = (end_idx < cmds.size()) ? (end_idx + 1u) : cmds.size();
                }
                break;
            }
            case NkUiCmdKind::ColumnBegin: {
                guikit::ColumnOptions co{};
                if (c.f0 >= 0.0) co.gap = keel::as<keel::f32>(c.f0);
                if (c.f1 >= 0.0) co.padding = guikit::Padding::All(keel::as<keel::f32>(c.f1));
                if (c.f2 >= 0.0) co.width = keel::as<keel::f32>(c.f2);
                if (c.f3 >= 0.0) co.height = keel::as<keel::f32>(c.f3);
                const keel::usize end_idx = findMatchingScopeEnd(cmds, io_idx);
                ++io_idx;
                if (auto sc = guikit::Column(ui, co)) {
                    renderCmdRange(ui, session, cmds, io_idx);
                } else {
                    io_idx = (end_idx < cmds.size()) ? (end_idx + 1u) : cmds.size();
                }
                break;
            }
            case NkUiCmdKind::SplitViewBegin: {
                keel::f32* rp = m_splitRatios.get(c.site_id);
                if (rp == nullptr) {
                    m_splitRatios.put(c.site_id, keel::clamp(keel::as<keel::f32>(c.f0), 0.1f, 0.9f));
                    rp = m_splitRatios.get(c.site_id);
                }
                guikit::SplitViewOptions so{};
                so.orientation = c.b0 ? guikit::Orientation::Vertical : guikit::Orientation::Horizontal;
                const keel::usize end_idx = findMatchingScopeEnd(cmds, io_idx);
                ++io_idx;
                if (auto sc = guikit::SplitView(ui, *rp, so)) {
                    renderCmdRange(ui, session, cmds, io_idx);
                } else {
                    io_idx = (end_idx < cmds.size()) ? (end_idx + 1u) : cmds.size();
                }
                break;
            }
            case NkUiCmdKind::TabBarBegin: {
                ++io_idx;
                auto bar = guikit::detail::TabBar::Open(ui, {});
                while (io_idx < cmds.size() && cmds[io_idx].kind != NkUiCmdKind::ScopeEnd) {
                    if (cmds[io_idx].kind == NkUiCmdKind::TabBegin) {
                        const WireNkUiCmd& tc = cmds[io_idx];
                        const keel::usize tend = findMatchingScopeEnd(cmds, io_idx);
                        ++io_idx;
                        if (auto pane = bar.Tab(ui.AllocText(tc.s0.as_ref()))) {
                            renderCmdRange(ui, session, cmds, io_idx);
                        } else {
                            io_idx = (tend < cmds.size()) ? (tend + 1u) : cmds.size();
                        }
                    } else {
                        renderCmdRange(ui, session, cmds, io_idx);
                        break;
                    }
                }
                if (io_idx < cmds.size() && cmds[io_idx].kind == NkUiCmdKind::ScopeEnd) {
                    ++io_idx;
                }
                break;
            }
            case NkUiCmdKind::TabBegin: {
                ++io_idx;
                renderCmdRange(ui, session, cmds, io_idx);
                break;
            }
            case NkUiCmdKind::ModalBegin: {
                bool open = true;
                const keel::usize end_idx = findMatchingScopeEnd(cmds, io_idx);
                ++io_idx;
                auto sc = guikit::detail::Modal::Open(ui, open, {});
                if (sc.closedByUser) {
                    WireNkUiEvent ev;
                    ev.kind = NkUiEventKind::ModalClose;
                    ev.site_id = c.site_id;
                    session.sendNkUiEvent(ev);
                }
                if (sc) {
                    if (!c.s0.empty()) {
                        guikit::Heading(ui, {.label = ui.AllocText(c.s0.as_ref())});
                    }
                    renderCmdRange(ui, session, cmds, io_idx);
                } else {
                    io_idx = (end_idx < cmds.size()) ? (end_idx + 1u) : cmds.size();
                }
                break;
            }
            case NkUiCmdKind::ScrollAreaBegin: {
                guikit::ScrollAreaOptions so{};
                if (c.f0 >= 0.0) so.gap = keel::as<keel::f32>(c.f0);
                if (c.f1 >= 0.0) so.padding = guikit::Padding::All(keel::as<keel::f32>(c.f1));
                if (c.f3 >= 0.0) so.height = keel::as<keel::f32>(c.f3);
                if (c.f4 >= 0.0) so.maxHeight = keel::as<keel::f32>(c.f4);
                const keel::usize end_idx = findMatchingScopeEnd(cmds, io_idx);
                ++io_idx;
                if (auto sc = guikit::ScrollArea(ui, so)) {
                    renderCmdRange(ui, session, cmds, io_idx);
                } else {
                    io_idx = (end_idx < cmds.size()) ? (end_idx + 1u) : cmds.size();
                }
                break;
            }
            case NkUiCmdKind::Heading: {
                guikit::Heading(ui, {
                    .label = ui.AllocText(c.s0.as_ref()),
                    .level = mapNkHeadingLevel(c.i0)
                });
                ++io_idx;
                break;
            }
            case NkUiCmdKind::Label: {
                guikit::Text(ui, ui.AllocText(c.s0.as_ref()));
                ++io_idx;
                break;
            }
            case NkUiCmdKind::Button: {
                guikit::ButtonOptions bo{};
                bo.icon = mapNkIcon(c.s1.as_ref());
                bo.variant = mapNkVariant(c.s2.as_ref());
                if (guikit::Button(ui, ui.AllocText(c.s0.as_ref()), bo).clicked) {
                    WireNkUiEvent ev;
                    ev.kind = NkUiEventKind::Click;
                    ev.site_id = c.site_id;
                    session.sendNkUiEvent(ev);
                }
                ++io_idx;
                break;
            }
            case NkUiCmdKind::Slider:
            case NkUiCmdKind::StepSlider: {
                keel::f64* vp = m_localF64.get(c.site_id);
                if (vp == nullptr) {
                    m_localF64.put(c.site_id, c.f0);
                    vp = m_localF64.get(c.site_id);
                }
                guikit::SliderOptions so{};
                if (c.kind == NkUiCmdKind::StepSlider) {
                    so.step = c.f3;
                }
                if (!c.s0.empty()) {
                    so.valueFormat = ui.AllocText(c.s0.as_ref());
                }
                if (guikit::detail::Slider::Run(ui, vp, nullptr, nullptr, c.f1, c.f2, so).changed) {
                    WireNkUiEvent ev;
                    ev.kind = NkUiEventKind::SetF64;
                    ev.site_id = c.site_id;
                    ev.f_val = *vp;
                    session.sendNkUiEvent(ev);
                }
                ++io_idx;
                break;
            }
            case NkUiCmdKind::ToggleSwitch: {
                bool val = c.b0;
                const bool ch = c.s0.empty()
                    ? guikit::Switch(ui, val).changed
                    : guikit::Switch(ui, ui.AllocText(c.s0.as_ref()), val).changed;
                if (ch) {
                    WireNkUiEvent ev;
                    ev.kind = NkUiEventKind::SetBool;
                    ev.site_id = c.site_id;
                    ev.b_val = val;
                    session.sendNkUiEvent(ev);
                }
                ++io_idx;
                break;
            }
            case NkUiCmdKind::Checkbox: {
                bool val = c.b0;
                const bool ch = c.s0.empty()
                    ? guikit::Checkbox(ui, val).changed
                    : guikit::Checkbox(ui, ui.AllocText(c.s0.as_ref()), val).changed;
                if (ch) {
                    WireNkUiEvent ev;
                    ev.kind = NkUiEventKind::SetBool;
                    ev.site_id = c.site_id;
                    ev.b_val = val;
                    session.sendNkUiEvent(ev);
                }
                ++io_idx;
                break;
            }
            case NkUiCmdKind::InputField: {
                keel::String* sp = m_localStr.get(c.site_id);
                if (sp == nullptr) {
                    m_localStr.put(c.site_id, c.s0.clone());
                    sp = m_localStr.get(c.site_id);
                }
                guikit::InputFieldOptions io{};
                if (!c.s1.empty()) {
                    io.placeholder = ui.AllocText(c.s1.as_ref());
                }
                if (guikit::InputField(ui, *sp, io).changed) {
                    WireNkUiEvent ev;
                    ev.kind = NkUiEventKind::SetString;
                    ev.site_id = c.site_id;
                    ev.s_val = sp->clone();
                    session.sendNkUiEvent(ev);
                }
                ++io_idx;
                break;
            }
            case NkUiCmdKind::Select: {
                keel::Array<keel::StringRef> refs;
                refs.reserve(c.items.size());
                for (keel::usize k = 0u; k < c.items.size(); ++k) {
                    refs.push_back(ui.AllocString(c.items[k].as_ref()));
                }
                guikit::SelectOptions so{};
                if (!c.s0.empty()) {
                    so.placeholder = ui.AllocText(c.s0.as_ref());
                }
                keel::i32 idx0 = (c.i0 >= 1) ? keel::as<keel::i32>(c.i0 - 1) : 0;
                if (guikit::detail::Select::Run(
                        ui, nullptr, &idx0, keel::StringSink{}, nullptr, refs.as_ref(), so).changed) {
                    WireNkUiEvent ev;
                    ev.kind = NkUiEventKind::SetIndex;
                    ev.site_id = c.site_id;
                    ev.i_val = keel::as<keel::i64>(idx0 + 1);
                    session.sendNkUiEvent(ev);
                }
                ++io_idx;
                break;
            }
            case NkUiCmdKind::CanvasWidget: {
                const keel::usize begin_draw = io_idx + 1u;
                const keel::usize end_idx = findMatchingScopeEnd(cmds, io_idx);
                guikit::CanvasWidgetOptions cwo{};
                if (c.f0 >= 0.0) cwo.width = keel::as<keel::f32>(c.f0);
                if (c.f1 >= 0.0) cwo.height = keel::as<keel::f32>(c.f1);
                cwo.intrinsicSize = {
                    (c.f0 >= 0.0) ? keel::as<keel::f32>(c.f0) : 320.0f,
                    (c.f1 >= 0.0) ? keel::as<keel::f32>(c.f1) : 180.0f
                };
                const keel::f64 vw = (c.f2 > 0.0) ? c.f2 : ((c.f0 > 0.0) ? c.f0 : 640.0);
                const keel::f64 vh = (c.f3 > 0.0) ? c.f3 : ((c.f1 > 0.0) ? c.f1 : 180.0);
                const keel::usize slice_idx = m_frameCanvasSlices.size();
                m_frameCanvasSlices.push_back(CanvasSlice{begin_draw, end_idx, vw, vh});
                const guikit::Response resp = guikit::CanvasWidget(
                    ui,
                    cwo,
                    PreviewCanvasThunk{this, slice_idx}
                );
                if (resp.rect.w > 1.0f && resp.rect.h > 1.0f) {
                    const keel::f64 rw = keel::as<keel::f64>(resp.rect.w);
                    const keel::f64 rh = keel::as<keel::f64>(resp.rect.h);
                    CanvasDim* prev = m_canvasDims.get(c.site_id);
                    if (prev == nullptr ||
                        keel::abs(prev->w - rw) >= 2.0 ||
                        keel::abs(prev->h - rh) >= 2.0) {
                        m_canvasDims.put(c.site_id, CanvasDim{rw, rh});
                        WireNkUiEvent ev;
                        ev.kind = NkUiEventKind::CanvasResize;
                        ev.site_id = c.site_id;
                        ev.w = rw;
                        ev.h = rh;
                        session.sendNkUiEvent(ev);
                    }
                }
                io_idx = (end_idx < cmds.size()) ? (end_idx + 1u) : cmds.size();
                break;
            }
            case NkUiCmdKind::Toast:
            case NkUiCmdKind::CanvasFillRect:
            case NkUiCmdKind::CanvasFillRoundedRect:
            case NkUiCmdKind::CanvasStrokePolyline:
            case NkUiCmdKind::CanvasDrawText:
            case NkUiCmdKind::ScopeEnd:
            default:
                ++io_idx;
                break;
        }
    }
}

void NkUiPreviewPanel::render(guikit::Context& ui, EngineSession& session) {
    const WireNkUiTree& tree = session.nkUiTree();
    if (tree.active != m_wasActive) {
        m_wasActive = tree.active;
        m_localF64.clear();
        m_localStr.clear();
        m_splitRatios.clear();
        m_canvasDims.clear();
    }
    const keel::u64 rev = session.nkUiTreeRevision();
    if (rev != m_lastSyncedRev) {
        m_lastSyncedRev = rev;
        for (keel::usize i = 0u; i < tree.cmds.size(); ++i) {
            const WireNkUiCmd& c = tree.cmds[i];
            if (c.kind == NkUiCmdKind::Slider || c.kind == NkUiCmdKind::StepSlider) {
                m_localF64.put(c.site_id, c.f0);
            } else if (c.kind == NkUiCmdKind::InputField) {
                m_localStr.put(c.site_id, c.s0.clone());
            } else if (c.kind == NkUiCmdKind::Toast && rev != m_lastToastRev) {
                keel::discard(guikit::ShowToast(ui, {
                    .message = ui.AllocText(c.s0.as_ref()),
                    .variant = mapNkVariant(c.s1.as_ref())
                }));
            }
        }
        m_lastToastRev = rev;
    }

    if (auto root = guikit::Column(ui, {
        .gap = 8.0f,
        .padding = guikit::Padding::All(12.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        if (!tree.active || tree.cmds.empty()) {
            guikit::Text(ui, "No active .nk UI app.");
            return;
        }
        m_frameCanvasSlices.clear();
        m_activeCmds = tree.cmds.as_ref();
        keel::usize idx = 0u;
        renderCmdRange(ui, session, m_activeCmds, idx);
        m_activeCmds = {};
    }
}

} // namespace numkit::ide
