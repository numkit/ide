#include <numkit/ide/views/widgets/folder_picker_dialog.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/scroll_area.hpp>
#include <guikit/overlays/modal.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/algo.h>
#include <keel/fs.h>

namespace numkit::ide {

void FolderPickerDialog::open(keel::StringRef initial_dir) {
    m_open = true;
    m_newDirMode = false;
    m_newDirName.clear();
    m_error.clear();
    const keel::StringRef start_dir = initial_dir.empty() ? keel::StringRef("/") : initial_dir;
    if (!navigate(start_dir) && start_dir != "/") {
        keel::discard(navigate("/"));
    }
}

bool FolderPickerDialog::navigate(keel::StringRef dir_path) {
    if (dir_path.empty()) {
        m_error = keel::String::from("Directory path is empty");
        return false;
    }
    const keel::String norm = keel::path_normalize(dir_path);
    if (!keel::fs_is_dir(norm.as_ref())) {
        m_error = keel::String::from("Directory does not exist");
        return false;
    }

    m_dir = norm.clone();
    m_pathInput = norm.clone();
    m_selectedPath.clear();
    m_error.clear();
    m_subdirs.clear();

    keel::discard(keel::fs_read_dir(m_dir.as_ref(), [&](const keel::DirEntry& ent) -> bool {
        if (!ent.is_dir || ent.name == "." || ent.name == "..") {
            return true;
        }
        m_subdirs.push_back(keel::String::from(ent.name));
        return true;
    }));
    keel::sort(m_subdirs.begin(), m_subdirs.end(), [](const keel::String& a, const keel::String& b) {
        return a < b;
    });
    return true;
}

void FolderPickerDialog::render(guikit::Context& ui, SelectCallback on_selected) {
    keel::String pending_nav{};
    keel::String pending_select{};

    if (auto modal = guikit::Modal(ui, m_open)) {
        if (auto card = guikit::Card(ui, {
            .gap = 10.0f,
            .padding = guikit::Padding::All(16.0f),
            .width = 480.0f,
            .surface = guikit::SurfaceRole::Raised
        })) {
            guikit::Heading(ui, {.label = "Choose Working Directory"});

            if (auto bar = guikit::Row(ui, {
                .gap = 4.0f,
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch
            })) {
                const keel::StringRef parent = keel::path_dirname(m_dir.as_ref());
                const bool has_parent = !parent.empty() && parent != m_dir.as_ref();
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ArrowUp(),
                    .square = true,
                    .tooltip = "Parent folder",
                    .disabled = !has_parent,
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    pending_nav = keel::String::from(parent);
                }

                const guikit::Response path_res = guikit::InputField(ui, m_pathInput, {
                    .placeholder = "Directory path...",
                    .size = guikit::UiSize::Sm,
                    .width = guikit::SizeMode::Stretch
                });
                if (path_res.submitted && !m_pathInput.empty()) {
                    pending_nav = m_pathInput.clone();
                }

                if (guikit::Button(ui, {
                    .icon = guikit::Icon::Plus(),
                    .square = true,
                    .tooltip = "New folder",
                    .disabled = m_dir.empty(),
                    .size = guikit::UiSize::Sm,
                    .style = m_newDirMode ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Outline,
                    .variant = m_newDirMode ? guikit::UiVariant::Primary : guikit::UiVariant::Default
                })) {
                    m_newDirMode = !m_newDirMode;
                    if (m_newDirMode) {
                        m_newDirName = keel::String::from("new_folder");
                        m_error.clear();
                    }
                }
            }

            if (m_newDirMode) {
                if (auto mk_row = guikit::Row(ui, {
                    .gap = 4.0f,
                    .align = guikit::Alignment::Center,
                    .width = guikit::SizeMode::Stretch
                })) {
                    const guikit::Response mk_res = guikit::InputField(ui, m_newDirName, {
                        .placeholder = "New folder name...",
                        .selectAllOnFocus = true,
                        .size = guikit::UiSize::Sm,
                        .width = guikit::SizeMode::Stretch
                    });
                    bool do_create = mk_res.submitted;
                    if (guikit::Button(ui, "Create", {
                        .disabled = m_newDirName.empty(),
                        .size = guikit::UiSize::Sm,
                        .variant = guikit::UiVariant::Primary
                    })) {
                        do_create = true;
                    }
                    if (do_create && !m_newDirName.empty() && !m_dir.empty()) {
                        const keel::String target = keel::path_join(m_dir.as_ref(), m_newDirName.as_ref());
                        const keel::Error err = keel::fs_create_dir(target.as_ref());
                        if (!err.is_ok()) {
                            m_error = keel::String::from("Failed to create folder");
                        } else {
                            m_newDirMode = false;
                            m_newDirName.clear();
                            pending_nav = keel::path_normalize(target.as_ref());
                        }
                    }
                }
            }

            if (!m_error.empty()) {
                guikit::Tag(ui, m_error.as_ref(), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }

            if (auto list = guikit::ScrollArea(ui, {
                .gap = 2.0f,
                .padding = guikit::Padding::All(4.0f),
                .width = guikit::SizeMode::Stretch,
                .height = 240.0f,
                .border = {.width = 1.0f},
                .size = guikit::UiSize::Sm
            })) {
                if (m_subdirs.empty()) {
                    guikit::Text(ui, "No subfolders in this directory", {
                        .role = guikit::TextRole::BodySmall,
                        .variant = guikit::UiVariant::Muted
                    });
                } else {
                    for (keel::usize i = 0u; i < m_subdirs.size(); ++i) {
                        const keel::String& name = m_subdirs[i];
                        const keel::String full = keel::path_normalize(
                            keel::path_join(m_dir.as_ref(), name.as_ref()).as_ref()
                        );
                        auto scope_id = ui.IdScope(full.as_ref());
                        const bool selected = (m_selectedPath == full);
                        const guikit::Response btn = guikit::Button(ui, {
                            .text = name.as_ref(),
                            .icon = guikit::Icon::Folder(),
                            .align = guikit::Alignment::Start,
                            .active = selected,
                            .size = guikit::UiSize::Sm,
                            .width = guikit::SizeMode::Stretch,
                            .style = selected ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
                            .variant = selected ? guikit::UiVariant::Primary : guikit::UiVariant::Default
                        });
                        if (btn.doubleClicked) {
                            pending_nav = full.clone();
                        } else if (btn.clicked) {
                            m_selectedPath = full.clone();
                        }
                    }
                }
            }

            const keel::StringRef chosen_preview = !m_selectedPath.empty()
                ? m_selectedPath.as_ref()
                : m_dir.as_ref();
            if (!chosen_preview.empty()) {
                guikit::Text(ui, chosen_preview, {
                    .role = guikit::TextRole::BodySmall,
                    .variant = guikit::UiVariant::Muted
                });
            }

            if (auto actions = guikit::Row(ui, {
                .gap = 8.0f,
                .justify = guikit::Justify::End,
                .width = guikit::SizeMode::Stretch
            })) {
                if (guikit::Button(ui, "Cancel", {.style = guikit::ButtonStyle::Ghost})) {
                    m_open = false;
                }
                if (guikit::Button(ui, "Select Folder", {
                    .disabled = chosen_preview.empty(),
                    .variant = guikit::UiVariant::Primary
                })) {
                    pending_select = keel::String::from(chosen_preview);
                    modal.Close();
                }
            }
        }
    }

    if (!pending_nav.empty()) {
        keel::discard(navigate(pending_nav.as_ref()));
    }
    if (!pending_select.empty()) {
        m_open = false;
        if (on_selected) {
            on_selected(pending_select.as_ref());
        }
    }
}

} // namespace numkit::ide
