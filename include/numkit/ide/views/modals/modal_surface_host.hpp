#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/style/state_color.hpp>
#include <keel/core.h>
#include <keel/math.h>

namespace numkit::ide {

/// Computed layout & Escape/backdrop policy for IDE full-surface modals (`FilesystemModal`, `WorkspaceModal`, `FiguresModal`).
struct ModalSurfaceFrame {
    keel::f32 width = 0.0f;
    keel::f32 height = 0.0f;
    guikit::Border border{};
    guikit::ModalOptions modal_opts{};
    bool editing_text = false;
    bool modal_busy = false;
    bool has_popup = false;
};

/// Resolves unified modal dimensions (`82%` viewport or `100%` fullscreen) and consistent Escape priority:
/// active popup -> focused text input (letting child widgets handle Escape first) -> caller step-up/submodal -> dismiss modal.
[[nodiscard]] inline ModalSurfaceFrame prepareModalSurfaceFrame(
    guikit::Context& ui,
    bool open,
    bool fullscreen,
    bool modal_busy,
    bool can_step_up = false,
    bool allow_escape_close_while_focused = false
) noexcept {
    const bool has_popup = ui.GetOpenPopupId().IsValid();
    const bool editing_text = open && ui.WantsTextInput() && !allow_escape_close_while_focused;

    const guikit::Vec2 vp = ui.GetLogicalViewport();
    const keel::f32 max_w = keel::max(280.0f, vp.x - 32.0f);
    const keel::f32 max_h = keel::max(220.0f, vp.y - 32.0f);

    ModalSurfaceFrame frame{};
    frame.width = fullscreen
        ? vp.x
        : keel::clamp(vp.x * 0.82f, keel::min(560.0f, max_w), max_w);
    frame.height = fullscreen
        ? vp.y
        : keel::clamp(vp.y * 0.82f, keel::min(400.0f, max_h), max_h);
    frame.border = fullscreen
        ? guikit::Border{.width = 0.0f, .radius = 0.0f}
        : guikit::Border{.width = 1.0f};
    frame.modal_opts = guikit::ModalOptions{
        .backdropOpacity = 0.55f,
        .closeOnBackdrop = !modal_busy,
        .closeOnEscape = !editing_text && !modal_busy && !has_popup && !can_step_up
    };
    frame.editing_text = editing_text;
    frame.modal_busy = modal_busy;
    frame.has_popup = has_popup;
    return frame;
}

/// Post-modal fallback: if no child widget inside the modal consumed `Escape`, blur the focused text input.
inline void finalizeModalSurfaceFrame(guikit::Context& ui, const ModalSurfaceFrame& frame) noexcept {
    if (frame.editing_text && !frame.modal_busy && !frame.has_popup && ui.ConsumeKey(guikit::Key::Escape)) {
        ui.ClearFocus();
    }
}

} // namespace numkit::ide
