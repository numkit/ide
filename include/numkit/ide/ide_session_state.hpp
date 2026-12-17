#pragma once

#include <guikit/style/palette.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/string.h>
#include <numkit/ide/value_formatter.hpp>
#include <numkit/ide/views/chrome/ide_toolbar.hpp>
#include <numkit/ide/views/panels/current_folder_panel.hpp>

namespace numkit::ide {

/// Persisted column visibility, sorting, and grouping preferences for the `Files` browser (`FilesPanel` & `numkit_files`).
struct IdeFilesBrowserSettings {
    bool show_date_modified = true;
    bool show_type = true;
    bool show_size = true;
    bool show_hidden_files = true;
    FolderSortKey sort_key = FolderSortKey::Name;
    bool sort_ascending = true;
    FolderGroupMode group_mode = FolderGroupMode::None;
};

/// Persisted per-tab state for a disk-backed script document in `IdeSessionState`.
struct IdeSavedOpenFile {
    keel::String path{};
    keel::String dock_id{};
    keel::u32 cursor_line = 1u;
    keel::u32 cursor_col = 1u;
    keel::f64 scroll_x = 0.0;
    keel::f64 scroll_y = 0.0;
    keel::Array<keel::u32> breakpoints{};

    [[nodiscard]] IdeSavedOpenFile clone() const {
        IdeSavedOpenFile out;
        out.path = path.clone();
        out.dock_id = dock_id.clone();
        out.cursor_line = cursor_line;
        out.cursor_col = cursor_col;
        out.scroll_x = scroll_x;
        out.scroll_y = scroll_y;
        out.breakpoints.reserve(breakpoints.size());
        for (keel::usize i = 0u; i < breakpoints.size(); ++i) {
            out.breakpoints.push_back(breakpoints[i]);
        }
        return out;
    }
};

/// Complete persisted workspace & UI configuration snapshot for `NumKit IDE`.
struct IdeSessionState {
    static constexpr keel::u32 kCurrentVersion = 1u;

    keel::i32 window_width = 1440;
    keel::i32 window_height = 860;
    bool window_maximized = false;

    guikit::ThemePreset theme_preset = guikit::ThemePreset::Dark;
    guikit::SyntaxPreset syntax_preset = guikit::SyntaxPreset::Auto;
    guikit::EditorScrollbarMode editor_scrollbar_mode = guikit::EditorScrollbarMode::Standard;

    keel::f32 editor_zoom = 1.0f;
    keel::f32 console_zoom = 1.0f;

    MatrixCopySettings inspector_copy{};
    MatrixStatsSettings inspector_stats{};
    InspectorColumnWidthSettings inspector_col_widths{};
    InspectorArrayViewMode inspector_cell_view_mode = InspectorArrayViewMode::Grid;
    InspectorArrayViewMode inspector_struct_view_mode = InspectorArrayViewMode::List;
    InspectorTableViewMode inspector_table_view_mode = InspectorTableViewMode::Data;
    keel::u32 workspace_columns_mask = kDefaultWorkspaceColMask;
    keel::u32 inspector_list_columns_mask = kDefaultInspectorListColMask;

    IdeSurfaceMode inspect_mode = IdeSurfaceMode::ModalDialog;
    IdeSurfaceMode figure_mode = IdeSurfaceMode::ModalDialog;
    IdeSurfaceMode files_mode = IdeSurfaceMode::ModalDialog;
    IdeFilesBrowserSettings files_browser{};
    bool auto_open_figures = false;
    bool auto_open_paused_file = true;
    bool stop_on_error = false;
    bool console_auto_execute_paste = false;

    bool show_files = true;
    bool show_workspace = true;
    bool show_figures = true;
    bool show_command = true;

    keel::String working_directory{};
    keel::Array<keel::String> search_paths{};
    keel::Array<keel::String> recent_working_dirs{};
    keel::Array<IdeSavedOpenFile> open_files{};
    keel::String active_file{};
    keel::String dock_layout{};
};

/// Returns the default OS user configuration file path (`<fs_config_dir>/numkit/ide_session.json`).
[[nodiscard]] keel::String defaultIdeSessionFilePath();

/// Serializes `state` into pretty-printed UTF-8 JSON.
[[nodiscard]] keel::String serializeIdeSessionJson(const IdeSessionState& state);

/// Parses `json_text` into `out_state` (preserving safe defaults for any omitted or unrecognized fields).
[[nodiscard]] bool parseIdeSessionJson(keel::StringRef json_text, IdeSessionState& out_state);

/// Loads `out_state` from `file_path` on disk. Returns false if the file does not exist or is malformed JSON.
[[nodiscard]] bool loadIdeSessionFromFile(keel::StringRef file_path, IdeSessionState& out_state);

/// Atomically writes `state` to `file_path` (creating parent directories as needed).
bool saveIdeSessionToFile(keel::StringRef file_path, const IdeSessionState& state);

} // namespace numkit::ide
