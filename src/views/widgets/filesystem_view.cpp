#include <numkit/ide/views/widgets/filesystem_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <numkit/ide/views/modals/modal_surface_host.hpp>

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
        .surface = guikit::SurfaceRole::Window,
        .clipChildren = true
    })) {
        // ── 1. Top Window / Modal HeaderBar (clean left brand, identical across Figures, Workspace & Filesystem) ─
        if (opts.show_title_bar) {
            auto popout_fn = [&]() {
                if (opts.on_popout) {
                    opts.on_popout(cur_dir, m_tree.selectedPath());
                }
            };
            auto toggle_fs_fn = [&]() {
                if (opts.on_toggle_fullscreen) {
                    opts.on_toggle_fullscreen();
                }
            };
            auto close_fn = [&]() {
                if (opts.on_close) {
                    opts.on_close();
                }
            };
            renderIdeSurfaceHeaderBar(ui, IdeSurfaceHeaderOptions{
                .title = "Filesystem",
                .icon = guikit::Icon::Folder(),
                .bind_to_window = opts.bind_to_window,
                .show_popout_button = opts.show_popout_button,
                .popout_tooltip = "Open Filesystem in separate window",
                .show_fullscreen_button = opts.show_fullscreen_button,
                .is_fullscreen = opts.is_fullscreen,
                .show_close_button = opts.show_close_button,
                .on_popout = popout_fn,
                .on_toggle_fullscreen = toggle_fs_fn,
                .on_close = close_fn
            });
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

            if (opts.allow_open_folder_shortcut &&
                !isModalBusy() &&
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
            opts.window_metrics_text,
            opts.allow_virtual_file_transfer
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
