#include <numkit/ide/ide_session_state.hpp>

#include <keel/fs.h>
#include <keel/json.h>
#include <keel/math.h>
#include <keel/utf8.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::StringRef themePresetKey(guikit::ThemePreset p) noexcept {
    switch (p) {
        case guikit::ThemePreset::Dark:              return "Dark";
        case guikit::ThemePreset::Light:             return "Light";
        case guikit::ThemePreset::Nord:              return "Nord";
        case guikit::ThemePreset::Dracula:           return "Dracula";
        case guikit::ThemePreset::CatppuccinMocha:   return "CatppuccinMocha";
        case guikit::ThemePreset::CatppuccinLatte:   return "CatppuccinLatte";
        case guikit::ThemePreset::Industrial:        return "Industrial";
        case guikit::ThemePreset::IndustrialLight:   return "IndustrialLight";
        case guikit::ThemePreset::HighContrastDark:  return "HighContrastDark";
        case guikit::ThemePreset::HighContrastLight: return "HighContrastLight";
        case guikit::ThemePreset::Classic98:         return "Classic98";
        case guikit::ThemePreset::Pulse:             return "Pulse";
        case guikit::ThemePreset::PulseLight:        return "PulseLight";
        case guikit::ThemePreset::Commander:         return "Commander";
    }
    return "Dark";
}

[[nodiscard]] bool parseThemePresetKey(keel::StringRef key, guikit::ThemePreset& out) noexcept {
    for (keel::usize i = 0u; i < guikit::kThemePresetCount; ++i) {
        const guikit::ThemePreset p = keel::from_underlying<guikit::ThemePreset>(i);
        if (keel::ascii_equals_ignore_case(key, themePresetKey(p)) ||
            keel::ascii_equals_ignore_case(key, guikit::ThemePresetName(p))) {
            out = p;
            return true;
        }
    }
    return false;
}

[[nodiscard]] keel::StringRef syntaxPresetKey(guikit::SyntaxPreset sp) noexcept {
    switch (sp) {
        case guikit::SyntaxPreset::Auto:          return "Auto";
        case guikit::SyntaxPreset::VsCodeDark:    return "VsCodeDark";
        case guikit::SyntaxPreset::Monokai:       return "Monokai";
        case guikit::SyntaxPreset::Dracula:       return "Dracula";
        case guikit::SyntaxPreset::OneDark:       return "OneDark";
        case guikit::SyntaxPreset::Solarized:     return "Solarized";
        case guikit::SyntaxPreset::GitHubLight:   return "GitHubLight";
        case guikit::SyntaxPreset::MatlabClassic: return "MatlabClassic";
    }
    return "Auto";
}

[[nodiscard]] bool parseSyntaxPresetKey(keel::StringRef key, guikit::SyntaxPreset& out) noexcept {
    for (keel::usize i = 0u; i < guikit::kSyntaxPresetCount; ++i) {
        const guikit::SyntaxPreset sp = keel::from_underlying<guikit::SyntaxPreset>(i);
        if (keel::ascii_equals_ignore_case(key, syntaxPresetKey(sp)) ||
            keel::ascii_equals_ignore_case(key, guikit::SyntaxPresetName(sp))) {
            out = sp;
            return true;
        }
    }
    return false;
}

[[nodiscard]] keel::StringRef surfaceModeKey(IdeSurfaceMode mode) noexcept {
    switch (mode) {
        case IdeSurfaceMode::SeparateWindow: return "SeparateWindow";
        case IdeSurfaceMode::ModalDialog:
        default:                             return "ModalDialog";
    }
}

[[nodiscard]] IdeSurfaceMode parseSurfaceModeKey(keel::StringRef key, IdeSurfaceMode fallback) noexcept {
    if (keel::ascii_equals_ignore_case(key, "SeparateWindow")) {
        return IdeSurfaceMode::SeparateWindow;
    }
    if (keel::ascii_equals_ignore_case(key, "ModalDialog")) {
        return IdeSurfaceMode::ModalDialog;
    }
    return fallback;
}

[[nodiscard]] keel::StringRef folderSortKeyName(FolderSortKey k) noexcept {
    switch (k) {
        case FolderSortKey::DateModified: return "DateModified";
        case FolderSortKey::Type:         return "Type";
        case FolderSortKey::Size:         return "Size";
        case FolderSortKey::Name:
        default:                          return "Name";
    }
}

[[nodiscard]] FolderSortKey parseFolderSortKeyName(keel::StringRef key, FolderSortKey fallback) noexcept {
    if (keel::ascii_equals_ignore_case(key, "DateModified")) return FolderSortKey::DateModified;
    if (keel::ascii_equals_ignore_case(key, "Type"))         return FolderSortKey::Type;
    if (keel::ascii_equals_ignore_case(key, "Size"))         return FolderSortKey::Size;
    if (keel::ascii_equals_ignore_case(key, "Name"))         return FolderSortKey::Name;
    return fallback;
}

[[nodiscard]] keel::StringRef folderGroupModeName(FolderGroupMode m) noexcept {
    switch (m) {
        case FolderGroupMode::Type: return "Type";
        case FolderGroupMode::Size: return "Size";
        case FolderGroupMode::None:
        default:                    return "None";
    }
}

[[nodiscard]] FolderGroupMode parseFolderGroupModeName(keel::StringRef key, FolderGroupMode fallback) noexcept {
    if (keel::ascii_equals_ignore_case(key, "Type")) return FolderGroupMode::Type;
    if (keel::ascii_equals_ignore_case(key, "Size")) return FolderGroupMode::Size;
    if (keel::ascii_equals_ignore_case(key, "None")) return FolderGroupMode::None;
    return fallback;
}

[[nodiscard]] keel::StringRef copyFormatKey(MatrixCopyFormat fmt) noexcept {
    switch (fmt) {
        case MatrixCopyFormat::Csv:  return "Csv";
        case MatrixCopyFormat::Tsv:  return "Tsv";
        case MatrixCopyFormat::Json: return "Json";
        case MatrixCopyFormat::Code: return "Code";
    }
    return "Csv";
}

[[nodiscard]] MatrixCopyFormat parseCopyFormatKey(keel::StringRef key, MatrixCopyFormat fallback) noexcept {
    if (keel::ascii_equals_ignore_case(key, "Csv"))  return MatrixCopyFormat::Csv;
    if (keel::ascii_equals_ignore_case(key, "Tsv"))  return MatrixCopyFormat::Tsv;
    if (keel::ascii_equals_ignore_case(key, "Json")) return MatrixCopyFormat::Json;
    if (keel::ascii_equals_ignore_case(key, "Code")) return MatrixCopyFormat::Code;
    return fallback;
}

[[nodiscard]] keel::StringRef editorScrollbarModeKey(guikit::EditorScrollbarMode mode) noexcept {
    switch (mode) {
        case guikit::EditorScrollbarMode::Standard: return "Standard";
        case guikit::EditorScrollbarMode::Minimap:  return "Minimap";
    }
    return "Standard";
}

[[nodiscard]] guikit::EditorScrollbarMode parseEditorScrollbarModeKey(
    keel::StringRef key,
    guikit::EditorScrollbarMode fallback
) noexcept {
    if (keel::ascii_equals_ignore_case(key, "Standard")) return guikit::EditorScrollbarMode::Standard;
    if (keel::ascii_equals_ignore_case(key, "Minimap"))  return guikit::EditorScrollbarMode::Minimap;
    return fallback;
}

[[nodiscard]] keel::StringRef copyPrecisionModeKey(MatrixCopyPrecisionMode mode) noexcept {
    switch (mode) {
        case MatrixCopyPrecisionMode::Full:    return "Full";
        case MatrixCopyPrecisionMode::Display: return "Display";
        case MatrixCopyPrecisionMode::Custom:  return "Custom";
    }
    return "Full";
}

[[nodiscard]] MatrixCopyPrecisionMode parseCopyPrecisionModeKey(
    keel::StringRef key,
    MatrixCopyPrecisionMode fallback
) noexcept {
    if (keel::ascii_equals_ignore_case(key, "Full"))    return MatrixCopyPrecisionMode::Full;
    if (keel::ascii_equals_ignore_case(key, "Display")) return MatrixCopyPrecisionMode::Display;
    if (keel::ascii_equals_ignore_case(key, "Custom"))  return MatrixCopyPrecisionMode::Custom;
    return fallback;
}

[[nodiscard]] keel::u32 parseStatMetricBit(keel::StringRef key) noexcept {
    for (keel::usize i = 0u; i < 9u; ++i) {
        if (keel::ascii_equals_ignore_case(key, kStatBarMetrics[i].key)) {
            return keel::to_underlying(kStatBarMetrics[i].flag);
        }
    }
    if (keel::ascii_equals_ignore_case(key, "count")) {
        return keel::to_underlying(StatBarFlag::Count);
    }
    return 0u;
}

[[nodiscard]] keel::u32 parseVarTableColBit(keel::StringRef key) noexcept {
    for (keel::usize i = 0u; i < kVarTableColCount; ++i) {
        if (keel::ascii_equals_ignore_case(key, kVarTableCols[i].json_key)) {
            return keel::to_underlying(kVarTableCols[i].flag);
        }
    }
    if (keel::ascii_equals_ignore_case(key, "count")) {
        return keel::to_underlying(VarTableColFlag::Count);
    }
    return 0u;
}

void writeVarTableColArray(keel::json::Writer& w, keel::StringRef field_name, keel::u32 mask) {
    w.key(field_name);
    w.begin_array();
    for (keel::usize i = 0u; i < kVarTableColCount; ++i) {
        if ((mask & keel::to_underlying(kVarTableCols[i].flag)) != 0u) {
            w.value(kVarTableCols[i].json_key);
        }
    }
    w.end_array();
}

void parseVarTableColArray(const keel::json::ValueView& arr, keel::u32& out_mask) noexcept {
    if (!arr.is_array()) {
        return;
    }
    keel::u32 mask = 0u;
    for (keel::usize i = 0u; i < arr.size(); ++i) {
        if (const auto k = arr[i].as_str(); k.has_value()) {
            mask |= parseVarTableColBit(*k);
        }
    }
    out_mask = mask;
}

} // namespace

keel::String defaultIdeSessionFilePath() {
    if (auto cfg = keel::fs_config_dir(); cfg.is_ok() && !cfg.value().empty()) {
        return keel::path_join(cfg.value().as_ref(), "numkit", "ide_session.json");
    }
    if (auto home = keel::fs_home_dir(); home.is_ok() && !home.value().empty()) {
        return keel::path_join(home.value().as_ref(), ".config", "numkit", "ide_session.json");
    }
    return keel::String::from("ide_session.json");
}

keel::String serializeIdeSessionJson(const IdeSessionState& state) {
    keel::String out;
    out.reserve(1024u);
    keel::json::Writer w(out, keel::json::WriteOptions::pretty_print(2u));

    w.begin_object();
    w.field("version", IdeSessionState::kCurrentVersion);

    w.key("window");
    w.begin_object();
    w.field("width", keel::clamp<keel::i32>(state.window_width, 320, 16384));
    w.field("height", keel::clamp<keel::i32>(state.window_height, 240, 16384));
    w.field("maximized", state.window_maximized);
    w.end_object();

    w.field("themePreset", themePresetKey(state.theme_preset));
    w.field("syntaxPreset", syntaxPresetKey(state.syntax_preset));
    w.field("editorScrollbarMode", editorScrollbarModeKey(state.editor_scrollbar_mode));
    w.field("editorZoom", keel::clamp(state.editor_zoom, 0.5f, 3.0f));
    w.field("consoleZoom", keel::clamp(state.console_zoom, 0.5f, 3.0f));

    w.key("view");
    w.begin_object();
    w.field("inspectMode", surfaceModeKey(state.inspect_mode));
    w.field("figureMode", surfaceModeKey(state.figure_mode));
    w.field("filesMode", surfaceModeKey(state.files_mode));
    w.field("autoOpenFigures", state.auto_open_figures);
    w.field("autoOpenPausedFile", state.auto_open_paused_file);
    w.field("stopOnError", state.stop_on_error);
    w.field("consoleAutoExecutePaste", state.console_auto_execute_paste);
    w.field("showFiles", state.show_files);
    w.field("showWorkspace", state.show_workspace);
    w.field("showFigures", state.show_figures);
    w.field("showCommand", state.show_command);
    w.end_object();

    w.key("inspectorCopy");
    w.begin_object();
    w.field("format", copyFormatKey(state.inspector_copy.format));
    w.field("precisionMode", copyPrecisionModeKey(state.inspector_copy.precision_mode));
    w.field("customPrecision", keel::clamp(state.inspector_copy.custom_precision, 0, 15));
    w.end_object();

    w.key("inspectorStats");
    w.begin_object();
    w.field("visible", state.inspector_stats.visible);
    w.key("metrics");
    w.begin_array();
    for (keel::usize i = 0u; i < 9u; ++i) {
        if ((state.inspector_stats.mask & keel::to_underlying(kStatBarMetrics[i].flag)) != 0u) {
            w.value(kStatBarMetrics[i].key);
        }
    }
    w.end_array();
    w.end_object();

    w.key("inspectorColumnWidths");
    w.begin_object();
    w.field("numericChars", keel::clamp(state.inspector_col_widths.numeric_chars, kMinInspectorColChars, kMaxInspectorColChars));
    w.field("cellChars", keel::clamp(state.inspector_col_widths.cell_chars, kMinInspectorColChars, kMaxInspectorColChars));
    w.end_object();

    w.field(
        "inspectorCellViewMode",
        (state.inspector_cell_view_mode == InspectorArrayViewMode::List) ? "List" : "Grid"
    );
    w.field(
        "inspectorStructViewMode",
        (state.inspector_struct_view_mode == InspectorArrayViewMode::Grid) ? "Grid" : "List"
    );
    w.field(
        "inspectorTableViewMode",
        (state.inspector_table_view_mode == InspectorTableViewMode::Columns) ? "Columns" : "Data"
    );

    writeVarTableColArray(w, "workspaceColumns", state.workspace_columns_mask & kAllVarTableColMask);
    writeVarTableColArray(w, "inspectorListColumns", state.inspector_list_columns_mask & kAllVarTableColMask);

    w.key("filesBrowser");
    w.begin_object();
    w.field("showDateModified", state.files_browser.show_date_modified);
    w.field("showType", state.files_browser.show_type);
    w.field("showSize", state.files_browser.show_size);
    w.field("showHiddenFiles", state.files_browser.show_hidden_files);
    w.field("sortKey", folderSortKeyName(state.files_browser.sort_key));
    w.field("sortAscending", state.files_browser.sort_ascending);
    w.field("groupMode", folderGroupModeName(state.files_browser.group_mode));
    w.end_object();

    w.field("workingDirectory", state.working_directory.as_ref());
    if (!state.search_paths.empty()) {
        w.key("searchPaths");
        w.begin_array();
        for (keel::usize i = 0u; i < state.search_paths.size(); ++i) {
            if (!state.search_paths[i].empty()) {
                w.value(state.search_paths[i].as_ref());
            }
        }
        w.end_array();
    }
    if (!state.recent_working_dirs.empty()) {
        w.key("recentWorkingDirectories");
        w.begin_array();
        for (keel::usize i = 0u; i < state.recent_working_dirs.size(); ++i) {
            if (!state.recent_working_dirs[i].empty()) {
                w.value(state.recent_working_dirs[i].as_ref());
            }
        }
        w.end_array();
    }
    w.field("activeFile", state.active_file.as_ref());

    w.key("openFiles");
    w.begin_array();
    for (keel::usize i = 0u; i < state.open_files.size(); ++i) {
        const IdeSavedOpenFile& f = state.open_files[i];
        if (f.path.empty()) {
            continue;
        }
        w.begin_object();
        w.field("path", f.path.as_ref());
        if (!f.dock_id.empty()) {
            w.field("dockId", f.dock_id.as_ref());
        }
        w.field("cursorLine", keel::max<keel::u32>(1u, f.cursor_line));
        w.field("cursorCol", keel::max<keel::u32>(1u, f.cursor_col));
        w.field("scrollX", keel::max(0.0, f.scroll_x));
        w.field("scrollY", keel::max(0.0, f.scroll_y));
        if (!f.breakpoints.empty()) {
            w.key("breakpoints");
            w.begin_array();
            for (keel::usize b = 0u; b < f.breakpoints.size(); ++b) {
                if (f.breakpoints[b] > 0u) {
                    w.value(f.breakpoints[b]);
                }
            }
            w.end_array();
        }
        w.end_object();
    }
    w.end_array();

    w.field("dockLayout", state.dock_layout.as_ref());

    w.end_object();
    w.finish();
    return out;
}

bool parseIdeSessionJson(keel::StringRef json_text, IdeSessionState& out_state) {
    const auto parsed = keel::json::parse(json_text);
    if (!parsed.is_ok()) {
        return false;
    }
    const keel::json::ValueView root = parsed.value().root();
    if (!root.is_object()) {
        return false;
    }

    IdeSessionState st{};

    if (const keel::json::ValueView win = root["window"]; win.is_object()) {
        st.window_width = keel::clamp<keel::i32>(win["width"].i32_or(st.window_width), 320, 16384);
        st.window_height = keel::clamp<keel::i32>(win["height"].i32_or(st.window_height), 240, 16384);
        st.window_maximized = win["maximized"].bool_or(st.window_maximized);
    }

    if (const auto tp = root["themePreset"].as_str(); tp.has_value()) {
        keel::discard(parseThemePresetKey(*tp, st.theme_preset));
    }
    if (const auto sp = root["syntaxPreset"].as_str(); sp.has_value()) {
        keel::discard(parseSyntaxPresetKey(*sp, st.syntax_preset));
    }
    if (const auto sb = root["editorScrollbarMode"].as_str(); sb.has_value()) {
        st.editor_scrollbar_mode = parseEditorScrollbarModeKey(*sb, st.editor_scrollbar_mode);
    }

    const bool has_explicit_editor_zoom = root["editorZoom"].is_number();
    if (has_explicit_editor_zoom) {
        const keel::f32 ez = root["editorZoom"].f32_or(1.0f);
        if (keel::is_finite(keel::as<keel::f64>(ez))) {
            st.editor_zoom = keel::clamp(ez, 0.5f, 3.0f);
        }
    }
    if (root["consoleZoom"].is_number()) {
        const keel::f32 cz = root["consoleZoom"].f32_or(1.0f);
        if (keel::is_finite(keel::as<keel::f64>(cz))) {
            st.console_zoom = keel::clamp(cz, 0.5f, 3.0f);
        }
    }

    if (const keel::json::ValueView view = root["view"]; view.is_object()) {
        if (const auto im = view["inspectMode"].as_str(); im.has_value()) {
            st.inspect_mode = parseSurfaceModeKey(*im, st.inspect_mode);
        }
        if (const auto fm = view["figureMode"].as_str(); fm.has_value()) {
            st.figure_mode = parseSurfaceModeKey(*fm, st.figure_mode);
        }
        if (const auto flm = view["filesMode"].as_str(); flm.has_value()) {
            st.files_mode = parseSurfaceModeKey(*flm, st.files_mode);
        }
        st.auto_open_figures = view["autoOpenFigures"].bool_or(st.auto_open_figures);
        st.auto_open_paused_file = view["autoOpenPausedFile"].bool_or(st.auto_open_paused_file);
        st.stop_on_error = view["stopOnError"].bool_or(st.stop_on_error);
        st.console_auto_execute_paste = view["consoleAutoExecutePaste"].bool_or(st.console_auto_execute_paste);
        st.show_files = view["showFiles"].bool_or(st.show_files);
        st.show_workspace = view["showWorkspace"].bool_or(st.show_workspace);
        st.show_figures = view["showFigures"].bool_or(st.show_figures);
        st.show_command = view["showCommand"].bool_or(st.show_command);
    }

    if (const keel::json::ValueView icopy = root["inspectorCopy"]; icopy.is_object()) {
        if (const auto fmt = icopy["format"].as_str(); fmt.has_value()) {
            st.inspector_copy.format = parseCopyFormatKey(*fmt, st.inspector_copy.format);
        }
        if (const auto pm = icopy["precisionMode"].as_str(); pm.has_value()) {
            st.inspector_copy.precision_mode = parseCopyPrecisionModeKey(*pm, st.inspector_copy.precision_mode);
        }
        st.inspector_copy.custom_precision = keel::clamp(
            icopy["customPrecision"].i32_or(st.inspector_copy.custom_precision),
            0,
            15
        );
    }

    if (const keel::json::ValueView istats = root["inspectorStats"]; istats.is_object()) {
        st.inspector_stats.visible = istats["visible"].bool_or(st.inspector_stats.visible);
        if (const keel::json::ValueView metrics = istats["metrics"]; metrics.is_array()) {
            keel::u32 mask = 0u;
            for (keel::usize i = 0u; i < metrics.size(); ++i) {
                if (const auto mkey = metrics[i].as_str(); mkey.has_value()) {
                    mask |= parseStatMetricBit(*mkey);
                }
            }
            st.inspector_stats.mask = mask;
        }
    }

    if (const keel::json::ValueView icw = root["inspectorColumnWidths"]; icw.is_object()) {
        st.inspector_col_widths.numeric_chars = keel::clamp(
            icw["numericChars"].i32_or(st.inspector_col_widths.numeric_chars),
            kMinInspectorColChars,
            kMaxInspectorColChars
        );
        st.inspector_col_widths.cell_chars = keel::clamp(
            icw["cellChars"].i32_or(st.inspector_col_widths.cell_chars),
            kMinInspectorColChars,
            kMaxInspectorColChars
        );
    }
    if (const auto cvm = root["inspectorCellViewMode"].as_str(); cvm.has_value()) {
        if (keel::ascii_equals_ignore_case(*cvm, "List")) {
            st.inspector_cell_view_mode = InspectorArrayViewMode::List;
        } else if (keel::ascii_equals_ignore_case(*cvm, "Grid")) {
            st.inspector_cell_view_mode = InspectorArrayViewMode::Grid;
        }
    }
    if (const auto svm = root["inspectorStructViewMode"].as_str(); svm.has_value()) {
        if (keel::ascii_equals_ignore_case(*svm, "Grid")) {
            st.inspector_struct_view_mode = InspectorArrayViewMode::Grid;
        } else if (keel::ascii_equals_ignore_case(*svm, "List")) {
            st.inspector_struct_view_mode = InspectorArrayViewMode::List;
        }
    }
    if (const auto tvm = root["inspectorTableViewMode"].as_str(); tvm.has_value()) {
        if (keel::ascii_equals_ignore_case(*tvm, "Columns")) {
            st.inspector_table_view_mode = InspectorTableViewMode::Columns;
        } else if (keel::ascii_equals_ignore_case(*tvm, "Data")) {
            st.inspector_table_view_mode = InspectorTableViewMode::Data;
        }
    }
    parseVarTableColArray(root["workspaceColumns"], st.workspace_columns_mask);
    parseVarTableColArray(root["inspectorListColumns"], st.inspector_list_columns_mask);

    if (const keel::json::ValueView fb = root["filesBrowser"]; fb.is_object()) {
        st.files_browser.show_date_modified = fb["showDateModified"].bool_or(st.files_browser.show_date_modified);
        st.files_browser.show_type = fb["showType"].bool_or(st.files_browser.show_type);
        st.files_browser.show_size = fb["showSize"].bool_or(st.files_browser.show_size);
        st.files_browser.show_hidden_files = fb["showHiddenFiles"].bool_or(st.files_browser.show_hidden_files);
        if (const auto sk = fb["sortKey"].as_str(); sk.has_value()) {
            st.files_browser.sort_key = parseFolderSortKeyName(*sk, st.files_browser.sort_key);
        }
        st.files_browser.sort_ascending = fb["sortAscending"].bool_or(st.files_browser.sort_ascending);
        if (const auto gm = fb["groupMode"].as_str(); gm.has_value()) {
            st.files_browser.group_mode = parseFolderGroupModeName(*gm, st.files_browser.group_mode);
        }
    }

    if (const auto wd = root["workingDirectory"].as_str(); wd.has_value() && !wd->empty()) {
        st.working_directory = keel::path_normalize(*wd);
    }
    if (const keel::json::ValueView sps = root["searchPaths"]; sps.is_array()) {
        const keel::usize n = keel::min<keel::usize>(sps.size(), 512u);
        st.search_paths.reserve(n);
        for (keel::usize i = 0u; i < n; ++i) {
            if (const auto p = sps[i].as_str(); p.has_value() && !p->empty()) {
                const keel::String norm = keel::path_normalize(*p);
                bool dup = false;
                for (keel::usize j = 0u; j < st.search_paths.size(); ++j) {
                    if (st.search_paths[j] == norm ||
                        keel::fs_same_file(st.search_paths[j].as_ref(), norm.as_ref())) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    st.search_paths.push_back(norm.clone());
                }
            }
        }
    }
    if (const keel::json::ValueView rwd = root["recentWorkingDirectories"]; rwd.is_array()) {
        const keel::usize n = keel::min<keel::usize>(rwd.size(), 20u);
        st.recent_working_dirs.reserve(n);
        for (keel::usize i = 0u; i < n; ++i) {
            if (const auto p = rwd[i].as_str(); p.has_value() && !p->empty()) {
                st.recent_working_dirs.push_back(keel::path_normalize(*p));
            }
        }
    }
    if (const auto af = root["activeFile"].as_str(); af.has_value() && !af->empty()) {
        st.active_file = keel::path_normalize(*af);
    }
    if (const auto dl = root["dockLayout"].as_str(); dl.has_value()) {
        st.dock_layout = keel::String::from(*dl);
    }

    if (const keel::json::ValueView files = root["openFiles"]; files.is_array()) {
        const keel::usize n = files.size();
        st.open_files.reserve(n);
        for (keel::usize i = 0u; i < n; ++i) {
            const keel::json::ValueView item = files[i];
            if (item.is_string()) {
                const keel::StringRef p = item.str_or();
                if (!p.empty()) {
                    IdeSavedOpenFile f{};
                    f.path = keel::path_normalize(p);
                    st.open_files.push_back(keel::move(f));
                }
                continue;
            }
            if (!item.is_object()) {
                continue;
            }
            const keel::StringRef p = item["path"].str_or();
            if (p.empty()) {
                continue;
            }
            IdeSavedOpenFile f{};
            f.path = keel::path_normalize(p);
            if (const auto did = item["dockId"].as_str(); did.has_value() && !did->empty()) {
                f.dock_id = keel::String::from(*did);
            }
            f.cursor_line = keel::max<keel::u32>(1u, item["cursorLine"].u32_or(1u));
            f.cursor_col = keel::max<keel::u32>(1u, item["cursorCol"].u32_or(1u));
            const keel::f64 sx = item["scrollX"].f64_or(0.0);
            const keel::f64 sy = item["scrollY"].f64_or(0.0);
            f.scroll_x = keel::is_finite(sx) ? keel::max(0.0, sx) : 0.0;
            f.scroll_y = keel::is_finite(sy) ? keel::max(0.0, sy) : 0.0;
            if (!has_explicit_editor_zoom && item["zoom"].is_number()) {
                const keel::f32 legacy_zm = item["zoom"].f32_or(1.0f);
                if (keel::is_finite(keel::as<keel::f64>(legacy_zm)) && keel::abs(legacy_zm - 1.0f) > 0.001f) {
                    st.editor_zoom = keel::clamp(legacy_zm, 0.5f, 3.0f);
                }
            }

            if (const keel::json::ValueView bps = item["breakpoints"]; bps.is_array()) {
                for (keel::usize b = 0u; b < bps.size(); ++b) {
                    const keel::u32 bp = bps[b].u32_or(0u);
                    if (bp > 0u) {
                        f.breakpoints.push_back(bp);
                    }
                }
            }
            st.open_files.push_back(keel::move(f));
        }
    }

    out_state = keel::move(st);
    return true;
}

bool loadIdeSessionFromFile(keel::StringRef file_path, IdeSessionState& out_state) {
    if (file_path.empty() || !keel::fs_is_file(file_path)) {
        return false;
    }
    const auto text_res = keel::fs_read_text(file_path);
    if (!text_res.is_ok()) {
        return false;
    }
    return parseIdeSessionJson(text_res.value().as_ref(), out_state);
}

bool saveIdeSessionToFile(keel::StringRef file_path, const IdeSessionState& state) {
    if (file_path.empty()) {
        return false;
    }
    const keel::StringRef parent = keel::path_dirname(file_path);
    if (!parent.empty() && !keel::fs_is_dir(parent)) {
        if (!keel::fs_create_dirs(parent).is_ok()) {
            return false;
        }
    }
    const keel::String json_text = serializeIdeSessionJson(state);
    return keel::fs_write_text_atomic(file_path, json_text.as_ref()).is_ok();
}

} // namespace numkit::ide
