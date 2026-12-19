#include <numkit/ide/views/widgets/filesystem_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <keel/format.h>
#include <keel/fs.h>

namespace numkit::ide {

FilesystemView::FilesystemView() {
    m_tree.setShowDateModified(true);
    m_tree.setShowType(true);
    m_tree.setShowSize(true);
}

void FilesystemView::setInternalWatcherEnabled(bool enabled) noexcept {
    m_internalWatcherEnabled = enabled;
    if (!enabled) {
        m_watcher.stop();
    }
}

keel::String FilesystemView::buildWindowTitle(const EngineSession& session) const {
    const keel::StringRef cur_path = !session.cwd().empty()
        ? session.cwd()
        : m_tree.displayedPath();
    if (cur_path.empty()) {
        return keel::String::from("NumKit Filesystem");
    }
    const keel::StringRef leaf = keel::path_basename(cur_path);
    if (!leaf.empty()) {
        return keel::format("NumKit — Filesystem ({})", leaf);
    }
    return keel::format("NumKit — Filesystem ({})", cur_path);
}

void FilesystemView::render(
    guikit::Context& ui,
    EngineSession& session,
    const FilesystemViewOptions& opts
) {
    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    WorkingDirBar& wd_bar = (opts.external_working_dir_bar != nullptr)
        ? *opts.external_working_dir_bar
        : m_ownedWdBar;
    const bool use_internal_picker = !opts.on_open_virtual_picker;

    const keel::StringRef cur_dir = !session.cwd().empty()
        ? session.cwd()
        : m_tree.displayedPath();

    if (m_internalWatcherEnabled) {
        m_watcher.set_watched_dir(cur_dir);
        if (m_watcher.consume_dirty()) {
            m_tree.refresh();
            ui.RequestRepaint(2);
        }
    }

    if (auto shell = guikit::Card(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .border = opts.border,
        .surface = guikit::SurfaceRole::Flat,
        .clipChildren = true
    })) {
        // ── 1. Top Window / Modal HeaderBar (clean left brand, identical across Figures, Workspace & Filesystem) ─
        if (opts.show_title_bar) {
            if (auto hb = guikit::HeaderBar(ui, {
                .title = "Filesystem",
                .icon = guikit::Icon::Folder(),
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
                            .tooltip = "Open Filesystem in separate window",
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Ghost
                        });
                        on_action_btn = on_action_btn || pop_btn.hovered || pop_btn.clicked || pop_btn.rect.Contains(mouse_pos);
                        if (pop_btn.clicked && opts.on_popout) {
                            opts.on_popout(cur_dir, m_tree.selectedPath());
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

        // ── 2. Unified Working Directory AddressBar (`[←] [→] [↑] + AddressBar + [Browse]`) ──
        if (auto nav_bar = guikit::Box(ui, {
            .direction = guikit::FlexDirection::Row,
            .gap = 4.0f,
            .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Fit,
            .background = guikit::StateColor{pal.surface}
        })) {
            ui.PushId("filesystem_view_wd");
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
                [this, &opts](keel::StringRef new_dir) {
                    m_tree.refresh();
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
                    [this, &opts](keel::StringRef new_dir) {
                        m_tree.refresh();
                        if (opts.on_cwd_changed) {
                            opts.on_cwd_changed(new_dir);
                        }
                    },
                    "Open Folder"
                );
            }

            if (!session.isConnected() && opts.show_disconnected_banner) {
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

            if (!opts.show_title_bar && opts.show_popout_button) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ExternalLink(),
                    .square = true,
                    .tooltip = "Open Filesystem in separate window",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    if (opts.on_popout) {
                        opts.on_popout(cur_dir, m_tree.selectedPath());
                    }
                }
            }
        }

        guikit::Separator(ui);

        // ── 3. Shared Multi-Column Directory Tree + Toolbar + StatusBar ──────
        auto tree_cwd_changed_fn = [&opts](keel::StringRef new_dir) {
            if (opts.on_cwd_changed) {
                opts.on_cwd_changed(new_dir);
            }
        };
        auto tree_fs_mutated_fn = [this, &opts]() {
            if (m_internalWatcherEnabled) {
                m_watcher.clear_dirty();
            }
            if (opts.on_fs_mutated) {
                opts.on_fs_mutated();
            }
        };

        ui.PushId("filesystem_view_tree");
        m_tree.render(
            ui,
            session,
            [&opts](keel::StringRef full_path) {
                if (opts.on_open_file) {
                    opts.on_open_file(full_path);
                }
            },
            [&opts](keel::StringRef full_path) {
                if (opts.on_run_script) {
                    opts.on_run_script(full_path);
                }
            },
            /*modal_layout=*/true,
            {},
            keel::FunctionRef<void()>(tree_fs_mutated_fn),
            keel::FunctionRef<void(keel::StringRef)>(tree_cwd_changed_fn),
            opts.window_metrics_text
        );
        ui.PopId();
    }

    if (use_internal_picker) {
        m_ownedFolderPicker.Render(ui, [this, &session, &opts](keel::StringRef selected_dir) {
            if (session.isConnected()) {
                keel::discard(session.setCwd(selected_dir));
            } else if (keel::fs_is_dir(selected_dir)) {
                session.setInitialCwd(selected_dir);
            }
            m_tree.refresh();
            if (opts.on_cwd_changed) {
                opts.on_cwd_changed(selected_dir);
            }
        });
    }
}

} // namespace numkit::ide
