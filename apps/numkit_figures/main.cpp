#include <guikit/native.hpp>
#include <guikit/webview.hpp>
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
#include <numkit/ide/views/widgets/figure/figures_view.hpp>

int main(int argc, char* argv[]) {
    keel::String connect_endpoint;
    keel::String ide_endpoint;
    keel::i32 initial_fig = -1;
    keel::i32 initial_axes = -1;
    bool initial_overview = false;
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
        } else if (arg == "--fig" && (i + 1) < arg_count) {
            const auto parsed = keel::parse_i64(keel::StringRef(argv[++i]));
            if (parsed.is_ok()) {
                initial_fig = keel::as<keel::i32>(parsed.value());
            }
        } else if (arg.starts_with("--fig=")) {
            const auto parsed = keel::parse_i64(arg.substr(6u));
            if (parsed.is_ok()) {
                initial_fig = keel::as<keel::i32>(parsed.value());
            }
        } else if (arg == "--axes" && (i + 1) < arg_count) {
            const auto parsed = keel::parse_i64(keel::StringRef(argv[++i]));
            if (parsed.is_ok()) {
                initial_axes = keel::as<keel::i32>(parsed.value());
            }
        } else if (arg.starts_with("--axes=")) {
            const auto parsed = keel::parse_i64(arg.substr(7u));
            if (parsed.is_ok()) {
                initial_axes = keel::as<keel::i32>(parsed.value());
            }
        } else if (arg == "--overview") {
            initial_overview = true;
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

    keel::f32 active_scale = cli_scale.value_or(1.0f);
    if (!theme_preset.has_value() || !cli_scale.has_value()) {
        numkit::ide::IdeSessionState saved_session{};
        const keel::String session_path = numkit::ide::defaultIdeSessionFilePath();
        const bool loaded = numkit::ide::loadIdeSessionFromFile(session_path.as_ref(), saved_session);
        if (!theme_preset.has_value()) {
            if (light_mode) {
                theme_preset = guikit::ThemePreset::Light;
            } else if (loaded) {
                theme_preset = saved_session.theme_preset;
            }
        }
        if (!cli_scale.has_value() && loaded) {
            active_scale = saved_session.ui_scale;
        }
    }

    guikit::MainWindow app({
        .title = "NumKit Figures",
        .width = 1080,
        .height = 740,
        .customTitleBar = custom_title_bar,
        .initialScale = active_scale,
        .initialThemeMode = light_mode ? guikit::ThemeMode::Light : guikit::ThemeMode::Dark,
        .initialThemePreset = theme_preset,
        .iconAsset = numkit::ide::appIconAssetPath()
    });
    auto html_provider = guikit::webview::CreateHtmlSurfaceProvider();
    if (html_provider) {
        if (app.GetPlatformWindow() != nullptr) {
            html_provider->BindHostWindow(app.GetPlatformWindow()->GetNativeWindowHandle());
        }
        html_provider->SetWakeCallback([&app]() {
            app.WakeUp();
        });
    }
    guikit::SetDefaultHtmlSurfaceProvider(html_provider.get());

    numkit::ide::EngineSession session;
    keel::String active_engine_ep = connect_endpoint.clone();
    if (!active_engine_ep.empty()) {
        keel::discard(session.connect(active_engine_ep.as_ref(), [&app]() {
            app.WakeUp();
        }));
    }

    numkit::ide::IdeCompanionClient companion;
    if (!ide_endpoint.empty()) {
        keel::discard(companion.connect(
            ide_endpoint.as_ref(),
            numkit::ide::IdeCompanionRole::Figures,
            [&app]() {
                app.WakeUp();
            }
        ));
    }

    numkit::ide::FiguresView fig_view;
    if (initial_overview) {
        fig_view.openOverview();
    } else {
        fig_view.openFigure(initial_fig, initial_axes);
    }

    guikit::ThemePreset active_theme = theme_preset.value_or(
        light_mode ? guikit::ThemePreset::Light : guikit::ThemePreset::Dark
    );

    const keel::String self_exe = (argc > 0 && argv[0] != nullptr)
        ? keel::String::from(argv[0])
        : numkit::ide::EngineSession::discoverFiguresExecutable();
    keel::Array<keel::ChildProcess> child_windows{};

    auto spawnChildFigure = [&](keel::i32 fig_id) {
        if (fig_id <= 0 || self_exe.empty() || active_engine_ep.empty()) {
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
        owned_args.push_back(keel::String::from("--fig"));
        owned_args.push_back(keel::format("{}", fig_id));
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

    keel::String last_title = keel::String::from("NumKit Figures");
    keel::u64 last_fig_push_rev = 0u;
    keel::u64 last_fig_scene_gen = 0u;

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
            .on_navigate_figures = [&](keel::i32 fid, keel::i32 aid, bool ov) {
                if (ov) {
                    fig_view.openOverview();
                } else {
                    if (session.isConnected() && fid > 0) {
                        bool known = false;
                        const auto figs = session.figures();
                        for (keel::usize i = 0u; i < figs.size(); ++i) {
                            if (figs[i].node_id == fid) { known = true; break; }
                        }
                        if (!known) {
                            keel::discard(session.awaitFreshFigureList());
                        }
                    }
                    fig_view.openFigure(fid, aid);
                }
            }
        });

        session.poll();
        session.servicePendingHostFileDialogs(ui);
        if (html_provider) {
            if (app.GetPlatformWindow() != nullptr) {
                html_provider->BindHostWindow(app.GetPlatformWindow()->GetNativeWindowHandle());
            }
            html_provider->Tick();
            if (html_provider->HasPendingFrames()) {
                ui.RequestRepaint(2);
            }
        }
        if (session.pushedFigureViewRevision() != last_fig_push_rev ||
            session.figureSceneGeneration() != last_fig_scene_gen) {
            last_fig_push_rev = session.pushedFigureViewRevision();
            last_fig_scene_gen = session.figureSceneGeneration();
            ui.RequestRepaint(1);
        }

        const keel::String cur_title = fig_view.buildWindowTitle();
        if (cur_title != last_title) {
            last_title = cur_title.clone();
            app.SetTitle(last_title.as_ref());
        }

        auto on_restart_fn = [&]() {
            keel::discard(companion.sendRequestRestartEngine());
        };

        const bool use_csd = app.IsCustomTitleBar();
        numkit::ide::FiguresViewOptions opts;
        opts.show_title_bar = use_csd;
        opts.bind_to_window = use_csd;
        opts.show_fig_switcher = true;
        opts.window_metrics_text = app.GetMetrics().GetStatusString();
        if (!active_engine_ep.empty() && !self_exe.empty()) {
            opts.on_open_figure_in_window = [&](keel::i32 fid) {
                spawnChildFigure(fid);
            };
        }
        if (companion.isConnected()) {
            opts.on_restart_engine = keel::FunctionRef<void()>(on_restart_fn);
        }
        fig_view.render(ui, session, opts);
    });
    if (html_provider) {
        html_provider->SetWakeCallback({});
    }
    guikit::SetDefaultHtmlSurfaceProvider(nullptr);

    companion.disconnect();
    session.stop();
    return rc;
}
