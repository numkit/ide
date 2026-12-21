#pragma once

#include <guikit/actions/button.hpp>
#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/graphics/icon.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/style/state_color.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/math.h>
#include <keel/string.h>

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
/// active popup/popover -> focused text input (letting child widgets handle Escape first) -> caller step-up/submodal -> dismiss modal.
[[nodiscard]] inline ModalSurfaceFrame prepareModalSurfaceFrame(
    guikit::Context& ui,
    bool open,
    bool fullscreen,
    bool modal_busy,
    bool can_step_up = false,
    bool allow_escape_close_while_focused = false
) noexcept {
    const bool has_popup = ui.GetOpenPopupId().IsValid() || ui.HasOpenTransientOverlay();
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

/// Shared options for dual-mode (embedded modal vs standalone CSD window) workbench `HeaderBar` chrome.
struct IdeSurfaceHeaderOptions {
    keel::StringRef title{};
    guikit::Icon icon{};
    bool bind_to_window = false;
    bool show_popout_button = false;
    bool popout_disabled = false;
    keel::StringRef popout_tooltip{"Open in separate window"};
    bool show_fullscreen_button = false;
    bool is_fullscreen = false;
    bool show_close_button = false;
    keel::FunctionRef<void()> on_popout{};
    keel::FunctionRef<void()> on_toggle_fullscreen{};
    keel::FunctionRef<void()> on_close{};
};

/// Renders unified workbench `HeaderBar`: native CSD window controls when `bind_to_window == true`,
/// or right-aligned `[Pop-out] [Expand/Restore] [Close]` modal controls + double-click caption fullscreen toggle when `false`.
inline void renderIdeSurfaceHeaderBar(guikit::Context& ui, const IdeSurfaceHeaderOptions& opts) {
    if (auto hb = guikit::HeaderBar(ui, {
        .title = opts.title,
        .icon = opts.icon,
        .showWindowTitle = false,
        .centerTitle = false,
        .showWindowControls = opts.bind_to_window,
        .bindToWindow = opts.bind_to_window,
        .allowDrag = opts.bind_to_window,
        .allowDoubleClickMaximize = opts.bind_to_window || opts.show_fullscreen_button,
        .size = guikit::UiSize::Sm
    })) {
        hb.Spacer();

        if (!opts.bind_to_window) {
            if (opts.show_popout_button) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ExternalLink(),
                    .square = true,
                    .tooltip = opts.popout_tooltip,
                    .disabled = opts.popout_disabled,
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    if (opts.on_popout) {
                        opts.on_popout();
                    }
                }
            }

            if (opts.show_fullscreen_button) {
                if (guikit::Button(ui, {
                    .icon = opts.is_fullscreen ? guikit::Icon::Collapse() : guikit::Icon::Expand(),
                    .square = true,
                    .tooltip = opts.is_fullscreen ? "Restore window size" : "Expand to full window",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    if (opts.on_toggle_fullscreen) {
                        opts.on_toggle_fullscreen();
                    }
                }
            }

            if (opts.show_close_button) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::Close(),
                    .square = true,
                    .tooltip = "Close (Esc)",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    if (opts.on_close) {
                        opts.on_close();
                    }
                }
            }

            if (opts.show_fullscreen_button && opts.on_toggle_fullscreen && hb.ConsumeCaptionDoubleClick()) {
                opts.on_toggle_fullscreen();
            }
        }
    }
}

} // namespace numkit::ide
