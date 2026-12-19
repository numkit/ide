#include <numkit/ide/views/widgets/terminal_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/math.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::u8 filterMaskForMode(TerminalFilterMode mode) noexcept {
    switch (mode) {
        case TerminalFilterMode::CommandsOnly:
            return guikit::kConsoleFilterCommand;
        case TerminalFilterMode::ProblemsOnly:
            return keel::as<keel::u8>(guikit::kConsoleFilterWarning | guikit::kConsoleFilterError);
        case TerminalFilterMode::All:
        default:
            return guikit::kConsoleFilterAll;
    }
}

} // namespace

void TerminalView::setFilterMode(TerminalFilterMode mode) noexcept {
    m_filterMode = mode;
    m_console.setFilterMask(filterMaskForMode(mode));
}

keel::String TerminalView::buildWindowTitle(const EngineSession& session) const {
    const keel::StringRef cur_path = session.cwd();
    if (cur_path.empty()) {
        return keel::String::from("NumKit Terminal");
    }
    const keel::StringRef leaf = keel::path_basename(cur_path);
    if (!leaf.empty()) {
        return keel::format("NumKit — Terminal ({})", leaf);
    }
    return keel::format("NumKit — Terminal ({})", cur_path);
}

void TerminalView::render(
    guikit::Context& ui,
    EngineSession& session,
    const TerminalViewOptions& opts
) {
    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    WorkingDirBar& wd_bar = (opts.external_working_dir_bar != nullptr)
        ? *opts.external_working_dir_bar
        : m_ownedWdBar;
    const bool use_internal_picker = opts.show_working_dir_bar && !opts.on_open_virtual_picker;

    const bool connected = session.isConnected();
    const bool paused = session.isDebugPaused();
    const bool busy = session.isBusy();

    if (auto shell = guikit::Card(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .border = opts.border,
        .surface = guikit::SurfaceRole::Flat,
        .clipChildren = true
    })) {
        // ── 1. Top Window / Modal HeaderBar (consistent with Filesystem, Workspace & Figures) ─
        if (opts.show_title_bar) {
            if (auto hb = guikit::HeaderBar(ui, {
                .title = "Terminal",
                .icon = guikit::Icon::ChevronRight(),
                .showWindowTitle = false,
                .centerTitle = false,
                .showWindowControls = opts.bind_to_window,
                .bindToWindow = opts.bind_to_window,
                .allowDrag = opts.bind_to_window,
                .allowDoubleClickMaximize = opts.bind_to_window,
                .size = guikit::UiSize::Sm
            })) {
                hb.Spacer();

                if (!opts.bind_to_window) {
                    const guikit::Vec2 mouse_pos = ui.GetMousePos();
                    bool on_action_btn = false;

                    if (opts.show_popout_button) {
                        const guikit::Response pop_btn = guikit::Button(ui, {
                            .icon = guikit::Icon::ExternalLink(),
                            .square = true,
                            .tooltip = "Open Terminal in separate window",
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || pop_btn.hovered || pop_btn.clicked || pop_btn.rect.Contains(mouse_pos);
                        if (pop_btn.clicked && opts.on_popout) {
                            opts.on_popout();
                        }
                    }

                    if (opts.show_fullscreen_button) {
                        const guikit::Response fs_btn = guikit::Button(ui, {
                            .icon = opts.is_fullscreen ? guikit::Icon::Collapse() : guikit::Icon::Expand(),
                            .square = true,
                            .tooltip = opts.is_fullscreen ? "Restore window size" : "Expand to full window",
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || fs_btn.hovered || fs_btn.clicked || fs_btn.rect.Contains(mouse_pos);
                        if (fs_btn.clicked && opts.on_toggle_fullscreen) {
                            opts.on_toggle_fullscreen();
                        }
                    }

                    if (opts.show_close_button) {
                        const guikit::Response close_btn = guikit::Button(ui, {
                            .icon = guikit::Icon::Close(),
                            .square = true,
                            .tooltip = "Close (Esc)",
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || close_btn.hovered || close_btn.clicked || close_btn.rect.Contains(mouse_pos);
                        if (close_btn.clicked && opts.on_close) {
                            opts.on_close();
                        }
                    }

                    if (opts.show_fullscreen_button &&
                        opts.on_toggle_fullscreen &&
                        !on_action_btn &&
                        !ui.GetOpenPopupId().IsValid() &&
                        hb.response.rect.w > 1.0f &&
                        hb.response.rect.Contains(mouse_pos) &&
                        ui.IsMouseDoubleClicked()) {
                        ui.ConsumeMouseClick();
                        opts.on_toggle_fullscreen();
                    }
                }
            }
        }

        // ── 2. Optional Working Directory Bar (shown in standalone REPL mode) ──
        if (opts.show_working_dir_bar) {
            if (auto nav_bar = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Row,
                .gap = 4.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.surface}
            })) {
                ui.PushId("terminal_view_wd");
                wd_bar.render(
                    ui,
                    session,
                    opts.window,
                    [this, &opts, use_internal_picker](keel::StringRef dir) {
                        if (use_internal_picker) {
                            m_ownedFolderPicker.Open(dir, {.title = "Choose Working Directory"});
                        } else if (opts.on_open_virtual_picker) {
                            opts.on_open_virtual_picker(dir);
                        }
                    },
                    [&opts](keel::StringRef new_dir) {
                        if (opts.on_cwd_changed) {
                            opts.on_cwd_changed(new_dir);
                        }
                    }
                );
                ui.PopId();

                if (!isModalBusy() &&
                    !opts.external_modal_busy &&
                    !ui.GetOpenPopupId().IsValid() &&
                    ui.ConsumeShortcut(guikit::KeyChord::Primary(guikit::Key::O, true))) {
                    wd_bar.promptAndSelectDirectory(
                        ui,
                        session,
                        opts.window,
                        [this, &opts, use_internal_picker](keel::StringRef dir) {
                            if (use_internal_picker) {
                                m_ownedFolderPicker.Open(dir, {.title = "Choose Working Directory"});
                            } else if (opts.on_open_virtual_picker) {
                                opts.on_open_virtual_picker(dir);
                            }
                        },
                        [&opts](keel::StringRef new_dir) {
                            if (opts.on_cwd_changed) {
                                opts.on_cwd_changed(new_dir);
                            }
                        },
                        "Open Folder"
                    );
                }
            }
            guikit::Separator(ui);
        }

        // ── 3. Compact Terminal Toolbar (Filters, Wrap, Interrupt, Copy, Clear) ─
        if (auto tb = guikit::Box(ui, {
            .direction = guikit::FlexDirection::Row,
            .gap = 4.0f,
            .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Fit,
            .background = guikit::StateColor{pal.surface}
        })) {
            ui.PushId("terminal_view_tb");

            auto filterBtn = [&](keel::StringRef label, TerminalFilterMode mode, keel::StringRef tip) {
                const bool active = (m_filterMode == mode);
                if (guikit::Button(ui, {
                    .text = label,
                    .tooltip = tip,
                    .size = guikit::UiSize::Sm,
                    .style = active ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
                    .variant = active ? guikit::UiVariant::Primary : guikit::UiVariant::Default
                })) {
                    setFilterMode(mode);
                }
            };

            filterBtn("All", TerminalFilterMode::All, "Show all transcript entries");
            filterBtn("Commands", TerminalFilterMode::CommandsOnly, "Show echoed commands only");
            filterBtn("Problems", TerminalFilterMode::ProblemsOnly, "Show warnings and errors only");

            guikit::Separator(ui, {.orientation = guikit::Orientation::Vertical});

            const bool wrap_on = m_console.wordWrap();
            if (guikit::Button(ui, {
                .text = "Wrap",
                .tooltip = "Toggle word wrap",
                .size = guikit::UiSize::Sm,
                .style = wrap_on ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
                .variant = wrap_on ? guikit::UiVariant::Primary : guikit::UiVariant::Default
            })) {
                m_console.setWordWrap(!wrap_on);
            }

            guikit::Spacer(ui);

            if (connected && (busy || paused)) {
                if (guikit::Button(ui, {
                    .text = "Interrupt",
                    .icon = guikit::Icon::Stop(),
                    .tooltip = "Interrupt execution (Ctrl+C)",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Soft,
                    .variant = guikit::UiVariant::Warning
                })) {
                    session.interruptTerminalExecution();
                }
            } else if (!connected && opts.show_disconnected_banner) {
                keel::discard(guikit::Tag(ui, "Engine disconnected", {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                }));
                if (opts.on_restart_engine) {
                    if (guikit::Button(ui, {
                        .text = "Restart Engine",
                        .icon = guikit::Icon::Refresh(),
                        .tooltip = "Restart the NumKit engine process",
                        .size = guikit::UiSize::Sm,
                        .style = guikit::ButtonStyle::Soft,
                        .variant = guikit::UiVariant::Primary
                    })) {
                        opts.on_restart_engine();
                    }
                }
            }

            if (guikit::Button(ui, {
                .text = "Copy",
                .icon = guikit::Icon::Copy(),
                .tooltip = "Copy full transcript",
                .disabled = (session.consoleBuffer().LineCount() == 0u),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                const keel::String transcript = session.transcript();
                ui.SetClipboardText(transcript.as_ref());
            }

            if (guikit::Button(ui, {
                .text = "Clear",
                .icon = guikit::Icon::Trash(),
                .tooltip = "Clear Terminal (clc)",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                session.clearTerminalTranscript();
            }

            if (!opts.show_title_bar && opts.show_popout_button) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ExternalLink(),
                    .square = true,
                    .tooltip = "Open Terminal in separate window",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    if (opts.on_popout) {
                        opts.on_popout();
                    }
                }
            }

            ui.PopId();
        }

        guikit::Separator(ui);

        // ── 4. Shared Interactive Console Surface ──────────────────────────────
        ui.PushId("terminal_view_console");
        m_console.render(
            ui,
            session,
            opts.on_location_click,
            opts.on_restart_engine,
            /*show_disconnected_banner=*/false,
            opts.on_auto_execute_changed
        );
        ui.PopId();

        // ── 5. Bottom Status Bar ───────────────────────────────────────────────
        if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
            const guikit::Color led = !connected
                ? ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger)
                : ((paused || busy)
                    ? ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Warning)
                    : ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Success));
            const keel::StringRef state_text = !connected
                ? keel::StringRef("Disconnected")
                : (paused ? keel::StringRef("Paused (K>>)") : (busy ? keel::StringRef("Busy") : keel::StringRef("Ready")));
            sb.Segment({.text = state_text, .dotColor = led, .priority = 10});
            sb.Separator();

            const guikit::ConsoleBuffer& cbuf = session.consoleBuffer();
            const keel::usize total_lines = cbuf.LineCount();
            keel::StringRef lines_text;
            if (m_filterMode == TerminalFilterMode::All) {
                lines_text = ui.Format("{} {}", total_lines, total_lines == 1u ? "line" : "lines");
            } else {
                const keel::u64 cur_rev = cbuf.Revision();
                if (!m_lineCountCacheValid ||
                    m_cachedLineBuf != &cbuf ||
                    m_cachedLineRev != cur_rev ||
                    m_cachedTotalLines != total_lines ||
                    m_cachedFilterMode != m_filterMode) {
                    const keel::u8 mask = filterMaskForMode(m_filterMode);
                    keel::usize vis_lines = 0u;
                    for (keel::usize i = 0u; i < total_lines; ++i) {
                        if ((guikit::ConsoleEntryFilterBit(cbuf.Line(i).kind) & mask) != 0u) {
                            ++vis_lines;
                        }
                    }
                    m_cachedLineBuf = &cbuf;
                    m_cachedLineRev = cur_rev;
                    m_cachedTotalLines = total_lines;
                    m_cachedFilterMode = m_filterMode;
                    m_cachedVisibleLines = vis_lines;
                    m_lineCountCacheValid = true;
                }
                lines_text = ui.Format(
                    "{} of {} {}",
                    m_cachedVisibleLines,
                    total_lines,
                    total_lines == 1u ? "line" : "lines"
                );
            }
            sb.Segment({.text = lines_text, .priority = 5});

            const keel::f32 zm = m_console.terminalZoom();
            if (keel::abs(zm - 1.0f) >= 0.01f) {
                sb.Separator();
                if (sb.Action({
                    .text = ui.Format("{}%", keel::round_i32(zm * 100.0f)),
                    .tooltip = "Reset zoom to 100%",
                    .priority = 2
                })) {
                    session.consoleBuffer().SetZoom(1.0f);
                    m_console.setTerminalZoom(1.0f);
                }
            }

            sb.Spacer();
            if (!opts.window_metrics_text.empty()) {
                sb.Segment({.text = opts.window_metrics_text, .priority = -1});
            }
        }
    }

    if (use_internal_picker) {
        m_ownedFolderPicker.Render(ui, [&session, &opts](keel::StringRef selected_dir) {
            if (session.isConnected()) {
                keel::discard(session.setCwd(selected_dir));
            } else if (keel::fs_is_dir(selected_dir)) {
                session.setInitialCwd(selected_dir);
            }
            if (opts.on_cwd_changed) {
                opts.on_cwd_changed(selected_dir);
            }
        });
    }
}

} // namespace numkit::ide
