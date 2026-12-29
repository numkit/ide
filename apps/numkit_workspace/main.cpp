#include <guikit/native.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/format.h>
#include <keel/number.h>
#include <keel/optional.h>
#include <keel/process.h>
#include <keel/string.h>
#include <numkit/ide/app_branding.hpp>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_companion.hpp>
#include <numkit/ide/ide_session_state.hpp>
#include <numkit/ide/value_formatter.hpp>
#include <numkit/ide/views/widgets/inspector_view.hpp>

int main(int argc, char* argv[]) {
    keel::String connect_endpoint;
    keel::String ide_endpoint;
    numkit::ide::InspectRoot initial_root{};
    keel::String initial_path_raw;
    bool light_mode = false;
    keel::Optional<guikit::ThemePreset> theme_preset = keel::kNullOpt;
    keel::Optional<keel::f32> cli_scale = keel::kNullOpt;
    bool custom_title_bar = true;

    const keel::i32 arg_count = keel::as<keel::i32>(argc);
    for (keel::i32 i = 1; i < arg_count; ++i) {
        const keel::StringRef arg(argv[i]);
        if (arg == "--connect" && (i + 1) < arg_count) {
            connect_endpoint = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--connect=")) {
            connect_endpoint = keel::String::from(arg.substr(10u));
        } else if (arg == "--ide-connect" && (i + 1) < arg_count) {
            ide_endpoint = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--ide-connect=")) {
            ide_endpoint = keel::String::from(arg.substr(14u));
        } else if (arg == "--root-kind" && (i + 1) < arg_count) {
            const keel::StringRef kv(argv[++i]);
            initial_root.kind = (kv == "file")
                ? numkit::ide::InspectRootKind::DataFile
                : numkit::ide::InspectRootKind::WorkspaceVar;
        } else if (arg.starts_with("--root-kind=")) {
            const keel::StringRef kv = arg.substr(12u);
            initial_root.kind = (kv == "file")
                ? numkit::ide::InspectRootKind::DataFile
                : numkit::ide::InspectRootKind::WorkspaceVar;
        } else if (arg == "--target" && (i + 1) < arg_count) {
            initial_root.target = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--target=")) {
            initial_root.target = keel::String::from(arg.substr(9u));
        } else if (arg == "--var" && (i + 1) < arg_count) {
            initial_root = numkit::ide::InspectRoot::workspaceVar(keel::StringRef(argv[++i]));
        } else if (arg.starts_with("--var=")) {
            initial_root = numkit::ide::InspectRoot::workspaceVar(arg.substr(6u));
        } else if (arg == "--file" && (i + 1) < arg_count) {
            initial_root = numkit::ide::InspectRoot::dataFile(keel::StringRef(argv[++i]));
        } else if (arg.starts_with("--file=")) {
            initial_root = numkit::ide::InspectRoot::dataFile(arg.substr(7u));
        } else if (arg == "--path" && (i + 1) < arg_count) {
            initial_path_raw = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--path=")) {
            initial_path_raw = keel::String::from(arg.substr(7u));
        } else if (arg == "--theme" && (i + 1) < arg_count) {
            const auto parsed = keel::parse_u64(keel::StringRef(argv[++i]));
            if (parsed.is_ok() && parsed.value() < guikit::kThemePresetCount) {
                theme_preset = keel::from_underlying<guikit::ThemePreset>(parsed.value());
            }
        } else if (arg.starts_with("--theme=")) {
            const auto parsed = keel::parse_u64(arg.substr(8u));
            if (parsed.is_ok() && parsed.value() < guikit::kThemePresetCount) {
                theme_preset = keel::from_underlying<guikit::ThemePreset>(parsed.value());
            }
        } else if (arg == "--light") {
            light_mode = true;
        } else if (arg == "--scale" && (i + 1) < arg_count) {
            const auto parsed = keel::parse_f32(keel::StringRef(argv[++i]));
            if (parsed.is_ok() && keel::is_finite(keel::as<keel::f64>(parsed.value()))) {
                cli_scale = keel::clamp(parsed.value(), 0.75f, 2.0f);
            }
        } else if (arg.starts_with("--scale=")) {
            const auto parsed = keel::parse_f32(arg.substr(8u));
            if (parsed.is_ok() && keel::is_finite(keel::as<keel::f64>(parsed.value()))) {
                cli_scale = keel::clamp(parsed.value(), 0.75f, 2.0f);
            }
        } else if (arg == "--system-titlebar") {
            custom_title_bar = false;
        }
    }

    numkit::ide::IdeSessionState saved_session{};
    const keel::String session_path = numkit::ide::defaultIdeSessionFilePath();
    const bool has_saved_session = numkit::ide::loadIdeSessionFromFile(session_path.as_ref(), saved_session);

    if (!theme_preset.has_value()) {
        if (light_mode) {
            theme_preset = guikit::ThemePreset::Light;
        } else if (has_saved_session) {
            theme_preset = saved_session.theme_preset;
        }
    }

    const keel::Array<numkit::ide::InspectStep> initial_path =
        numkit::ide::decodeInspectPath(initial_path_raw.as_ref());

    keel::String init_title = initial_root.empty()
        ? keel::String::from("NumKit Workspace")
        : keel::format("NumKit \xE2\x80\x94 Inspector ({})",
                       numkit::ide::formatInspectDisplayTitle(initial_root, initial_path.as_ref()));

    keel::f32 active_scale = cli_scale.value_or(has_saved_session ? saved_session.ui_scale : 1.0f);

    guikit::MainWindow app({
        .title = init_title.as_ref(),
        .width = 1040,
        .height = 720,
        .customTitleBar = custom_title_bar,
        .initialScale = active_scale,
        .initialThemeMode = light_mode ? guikit::ThemeMode::Light : guikit::ThemeMode::Dark,
        .initialThemePreset = theme_preset,
        .iconAsset = numkit::ide::appIconAssetPath()
    });

    numkit::ide::EngineSession session;
    session.setWorkspaceStatsScope(numkit::ide::VarStatsScope::None);
    keel::String active_engine_ep = connect_endpoint.clone();
    guikit::ThemePreset active_theme = theme_preset.has_value()
        ? *theme_preset
        : (light_mode ? guikit::ThemePreset::Light : guikit::ThemePreset::Dark);
    if (!active_engine_ep.empty()) {
        keel::discard(session.connect(active_engine_ep.as_ref(), [&app]() {
            app.WakeUp();
        }));
    }

    numkit::ide::IdeCompanionClient companion;
    if (!ide_endpoint.empty()) {
        keel::discard(companion.connect(
            ide_endpoint.as_ref(),
            numkit::ide::IdeCompanionRole::Workspace,
            [&app]() {
                app.WakeUp();
            }
        ));
    }

    numkit::ide::InspectorView inspector_view;
    if (has_saved_session) {
        inspector_view.setCopySettings(saved_session.inspector_copy);
        inspector_view.setStatsSettings(saved_session.inspector_stats);
        inspector_view.setColumnWidthSettings(saved_session.inspector_col_widths);
        inspector_view.setCellViewMode(saved_session.inspector_cell_view_mode);
        inspector_view.setStructViewMode(saved_session.inspector_struct_view_mode);
        inspector_view.setTableViewMode(saved_session.inspector_table_view_mode);
        inspector_view.setSignalSettings(saved_session.inspector_signal);
        inspector_view.setListColumnsMask(saved_session.inspector_list_columns_mask);
    }
    if (!initial_root.empty()) {
        inspector_view.openTarget(initial_root, initial_path.as_ref());
    } else {
        inspector_view.openWorkspace();
    }

    const keel::String self_exe = (argc > 0 && argv[0] != nullptr)
        ? keel::String::from(argv[0])
        : numkit::ide::EngineSession::discoverWorkspaceExecutable();
    keel::Array<keel::ChildProcess> child_windows{};

    auto spawnChildWorkspace = [&](keel::StringRef var_name) {
        if (var_name.empty() || self_exe.empty() || active_engine_ep.empty()) {
            return;
        }
        keel::Array<keel::String> owned_args;
        owned_args.push_back(self_exe.clone());
        owned_args.push_back(keel::String::from("--connect"));
        owned_args.push_back(active_engine_ep.clone());
        if (!ide_endpoint.empty()) {
            owned_args.push_back(keel::String::from("--ide-connect"));
            owned_args.push_back(ide_endpoint.clone());
        }
        owned_args.push_back(keel::String::from("--root-kind"));
        owned_args.push_back(keel::String::from("workspace"));
        owned_args.push_back(keel::String::from("--target"));
        owned_args.push_back(keel::String::from(var_name));
        owned_args.push_back(keel::String::from("--theme"));
        owned_args.push_back(keel::format("{}", keel::to_underlying(active_theme)));
        owned_args.push_back(keel::String::from("--scale"));
        owned_args.push_back(keel::format("{}", active_scale));
        if (!custom_title_bar) {
            owned_args.push_back(keel::String::from("--system-titlebar"));
        }

        keel::Array<keel::StringRef> spawn_argv;
        spawn_argv.reserve(owned_args.size());
        for (keel::usize i = 0u; i < owned_args.size(); ++i) {
            spawn_argv.push_back(owned_args[i].as_ref());
        }
        app.AllowForegroundTransfer();
        auto child_res = keel::ChildProcess::spawn(spawn_argv.as_ref());
        if (child_res.is_ok()) {
            child_windows.push_back(keel::move(child_res.value()));
        }
    };

    keel::String last_title = init_title.clone();

    const keel::i32 rc = app.Run([&](guikit::Context& ui) {
        keel::usize ci = 0u;
        while (ci < child_windows.size()) {
            auto wr = child_windows[ci].try_wait();
            if (wr.is_err() || wr.value().has_value()) {
                child_windows.swap_remove(ci);
            } else {
                ++ci;
            }
        }

        companion.poll(numkit::ide::IdeCompanionClientCallbacks{
            .on_sync_state = [&](const numkit::ide::IdeCompanionSyncSnapshot& snap) {
                active_theme = snap.theme_preset;
                active_scale = snap.ui_scale;
                app.SetShellThemePreset(snap.theme_preset);
                app.SetShellScale(snap.ui_scale);
                if (!snap.engine_endpoint.empty() &&
                    (snap.engine_endpoint != active_engine_ep || !session.isConnected())) {
                    active_engine_ep = snap.engine_endpoint.clone();
                    keel::discard(session.connect(active_engine_ep.as_ref(), [&app]() {
                        app.WakeUp();
                    }));
                }
            },
            .on_theme_changed = [&](guikit::ThemePreset preset) {
                active_theme = preset;
                app.SetShellThemePreset(preset);
            },
            .on_ui_scale_changed = [&](keel::f32 scale) {
                active_scale = scale;
                app.SetShellScale(scale);
            },
            .on_focus_window = [&]() {
                app.Focus();
            },
            .on_navigate_workspace = [&](const numkit::ide::InspectRoot& root, keel::StringRef encoded_path) {
                if (root.empty()) {
                    inspector_view.openWorkspace();
                } else {
                    const keel::Array<numkit::ide::InspectStep> decoded =
                        numkit::ide::decodeInspectPath(encoded_path);
                    inspector_view.openTarget(root, decoded.as_ref());
                }
            }
        });

        session.setWorkspaceStatsScope(inspector_view.requiredWorkspaceStatsScope());
        session.poll();

        const keel::String cur_title = inspector_view.buildWindowTitle();
        if (cur_title != last_title) {
            last_title = cur_title.clone();
            app.SetTitle(last_title.as_ref());
        }

        auto on_restart_fn = [&]() {
            keel::discard(companion.sendRequestRestartEngine());
        };

        const bool use_csd = app.IsCustomTitleBar();
        numkit::ide::InspectorViewOptions opts;
        opts.show_title_bar = use_csd;
        opts.bind_to_window = use_csd;
        opts.show_var_switcher = true;
        opts.can_escape_close = false;
        opts.window_metrics_text = app.GetMetrics().GetStatusString();
        if (!active_engine_ep.empty() && !self_exe.empty()) {
            opts.on_open_var_in_window = [&](keel::StringRef var_name) {
                spawnChildWorkspace(var_name);
            };
        }
        if (companion.isConnected()) {
            opts.on_restart_engine = keel::FunctionRef<void()>(on_restart_fn);
        }
        inspector_view.render(ui, session, opts);
    });

    companion.disconnect();
    session.stop();
    return rc;
}
