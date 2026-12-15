#include <numkit/ide/views/panels/files_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <keel/fs.h>
#include <keel/math.h>

namespace numkit::ide {

FilesPanel::FilesPanel() {
    m_folder.setShowDateModified(true);
    m_folder.setShowType(true);
    m_folder.setShowSize(true);
}

void FilesPanel::open() noexcept {
    m_open = true;
    m_folder.refresh();
}

void FilesPanel::close() noexcept {
    m_open = false;
    m_fullscreen = false;
}

void FilesPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    WorkingDirBar& working_dir_bar,
    guikit::MainWindow* window,
    OpenFileCallback on_open_file,
    RunScriptCallback on_run_script,
    BrowseVirtualCallback on_open_virtual_picker,
    CwdChangedCallback on_cwd_changed,
    keel::FunctionRef<void()> on_fs_mutated,
    bool external_modal_busy
) {
    const bool modal_busy = m_open && (m_folder.isSubModalOpen() || external_modal_busy);
    const bool editing_text = m_open && ui.WantsTextInput();
    const bool has_popup = ui.GetOpenPopupId().IsValid();
    if (editing_text && !modal_busy && !has_popup && ui.ConsumeKey(guikit::Key::Escape)) {
        ui.ClearFocus();
    }

    bool close_after_open = false;

    if (auto modal = guikit::Modal(ui, m_open, {
        .backdropOpacity = 0.55f,
        .closeOnBackdrop = !modal_busy,
        .closeOnEscape = !editing_text && !modal_busy && !has_popup
    })) {
        const guikit::Vec2 vp = ui.GetLogicalViewport();
        const keel::f32 max_w = keel::max(280.0f, vp.x - 32.0f);
        const keel::f32 max_h = keel::max(220.0f, vp.y - 32.0f);
        const keel::f32 card_w = m_fullscreen
            ? vp.x
            : keel::clamp(vp.x * 0.82f, keel::min(560.0f, max_w), max_w);
        const keel::f32 card_h = m_fullscreen
            ? vp.y
            : keel::clamp(vp.y * 0.82f, keel::min(400.0f, max_h), max_h);

        const guikit::Border card_border = m_fullscreen
            ? guikit::Border{.width = 0.0f, .radius = 0.0f}
            : guikit::Border{.width = 1.0f};

        const guikit::ThemePalette& pal = ui.GetTheme().palette;
        const keel::StringRef cur_path = !session.cwd().empty()
            ? session.cwd()
            : m_folder.displayedPath();
        const keel::StringRef folder_leaf = keel::path_basename(cur_path);
        const keel::StringRef center_label = !folder_leaf.empty() ? folder_leaf : cur_path;

        if (auto shell = guikit::Card(ui, {
            .gap = 0.0f,
            .padding = guikit::Padding::All(0.0f),
            .width = card_w,
            .height = card_h,
            .border = card_border,
            .surface = guikit::SurfaceRole::Flat,
            .clipChildren = true
        })) {
            // ── 1. Top Modal HeaderBar (identical chrome to Inspector & Figure) ──
            if (auto hb = guikit::HeaderBar(ui, {
                .title = "Files",
                .icon = guikit::Icon::Folder(),
                .showWindowTitle = false,
                .centerTitle = false,
                .showWindowControls = false,
                .bindToWindow = false,
                .allowDrag = false,
                .allowDoubleClickMaximize = false,
                .size = guikit::UiSize::Sm,
                .centerText = center_label
            })) {
                hb.Spacer();

                const guikit::Vec2 mouse_pos = ui.GetMousePos();
                bool on_action_btn = false;

                const guikit::Response fs_btn = guikit::Button(ui, {
                    .icon = m_fullscreen ? guikit::Icon::Collapse() : guikit::Icon::Expand(),
                    .square = true,
                    .tooltip = m_fullscreen ? "Restore window size" : "Expand to full window",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                });
                on_action_btn = on_action_btn || fs_btn.hovered || fs_btn.clicked || fs_btn.rect.Contains(mouse_pos);
                if (fs_btn.clicked) {
                    m_fullscreen = !m_fullscreen;
                }

                const guikit::Response close_btn = guikit::Button(ui, {
                    .icon = guikit::Icon::Close(),
                    .square = true,
                    .tooltip = "Close (Esc)",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                });
                on_action_btn = on_action_btn || close_btn.hovered || close_btn.clicked || close_btn.rect.Contains(mouse_pos);
                if (close_btn.clicked) {
                    modal.Close();
                }

                if (!on_action_btn &&
                    !ui.GetOpenPopupId().IsValid() &&
                    hb.response.rect.w > 1.0f &&
                    hb.response.rect.Contains(mouse_pos) &&
                    ui.IsMouseDoubleClicked()) {
                    ui.ConsumeMouseClick();
                    m_fullscreen = !m_fullscreen;
                }
            }

            // ── 2. Unified Working Directory AddressBar (`← → ↑ [C: > ...] [Browse]`) ──
            if (auto nav_bar = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Row,
                .gap = 4.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.surface}
            })) {
                ui.PushId("files_modal_wd");
                working_dir_bar.render(
                    ui,
                    session,
                    window,
                    [&on_open_virtual_picker](keel::StringRef dir) {
                        if (on_open_virtual_picker) {
                            on_open_virtual_picker(dir);
                        }
                    },
                    [this, &on_cwd_changed](keel::StringRef new_dir) {
                        m_folder.refresh();
                        if (on_cwd_changed) {
                            on_cwd_changed(new_dir);
                        }
                    }
                );
                ui.PopId();
            }

            guikit::Separator(ui);

            // ── 3. Shared Multi-Column Directory Tree + Toolbar + StatusBar ──
            ui.PushId("files_modal_tree");
            m_folder.render(
                ui,
                session,
                [&on_open_file, &close_after_open](keel::StringRef full_path) {
                    if (on_open_file) {
                        on_open_file(full_path);
                    }
                    close_after_open = true;
                },
                [&on_run_script, &close_after_open](keel::StringRef full_path) {
                    if (on_run_script) {
                        on_run_script(full_path);
                    }
                    close_after_open = true;
                },
                /*modal_layout=*/true,
                {},
                on_fs_mutated
            );
            ui.PopId();
        }
    }

    if (close_after_open || !m_open) {
        close();
    }
}

} // namespace numkit::ide
