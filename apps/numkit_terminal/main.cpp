#include <guikit/native.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/fs.h>
#include <keel/math.h>
#include <keel/number.h>
#include <keel/optional.h>
#include <keel/process.h>
#include <keel/string.h>
#include <numkit/ide/app_branding.hpp>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_companion.hpp>
#include <numkit/ide/ide_session_state.hpp>
#include <numkit/ide/views/widgets/terminal_view.hpp>

namespace {

[[nodiscard]] keel::String discoverSiblingIdeExecutable() {
    const keel::String exe_name = keel::format("numkit_ide{}", keel::process_exe_extension());
    if (const auto exe_dir = keel::fs_exe_dir(); exe_dir.is_ok()) {
        keel::String same_dir = keel::path_join(*exe_dir, exe_name);
        if (keel::fs_exists(same_dir)) {
            return same_dir;
        }
    }
    return {};
}

} // namespace

int main(int argc, char* argv[]) {
    keel::String connect_endpoint;
    keel::String ide_endpoint;
    keel::String initial_dir;
    keel::String numkit_exe_hint;
    bool light_mode = false;
    keel::Optional<guikit::ThemePreset> theme_preset = keel::kNullOpt;
    keel::Optional<guikit::SyntaxPreset> syntax_preset = keel::kNullOpt;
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
        } else if (arg == "--dir" && (i + 1) < arg_count) {
            initial_dir = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--dir=")) {
            initial_dir = keel::String::from(arg.substr(6u));
        } else if (arg == "--numkit-exe" && (i + 1) < arg_count) {
            numkit_exe_hint = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--numkit-exe=")) {
            numkit_exe_hint = keel::String::from(arg.substr(13u));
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
        } else if (arg == "--syntax" && (i + 1) < arg_count) {
            const auto parsed = keel::parse_u64(keel::StringRef(argv[++i]));
            if (parsed.is_ok() && parsed.value() < guikit::kSyntaxPresetCount) {
                syntax_preset = keel::from_underlying<guikit::SyntaxPreset>(parsed.value());
            }
        } else if (arg.starts_with("--syntax=")) {
            const auto parsed = keel::parse_u64(arg.substr(9u));
            if (parsed.is_ok() && parsed.value() < guikit::kSyntaxPresetCount) {
                syntax_preset = keel::from_underlying<guikit::SyntaxPreset>(parsed.value());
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

    const keel::String session_path = numkit::ide::defaultIdeSessionFilePath();
    numkit::ide::IdeSessionState saved_session{};
    const bool has_saved = !session_path.empty() &&
                           numkit::ide::loadIdeSessionFromFile(session_path.as_ref(), saved_session);

    if (!theme_preset.has_value()) {
        if (light_mode) {
            theme_preset = guikit::ThemePreset::Light;
        } else if (has_saved) {
            theme_preset = saved_session.theme_preset;
        }
    }
    if (!syntax_preset.has_value() && has_saved) {
        syntax_preset = saved_session.syntax_preset;
    }

    const keel::f32 initial_scale = cli_scale.has_value()
        ? *cli_scale
        : (has_saved ? saved_session.ui_scale : 1.0f);

    guikit::MainWindow app({
        .title = "NumKit Terminal",
        .width = 1040,
        .height = 680,
        .customTitleBar = custom_title_bar,
        .initialScale = initial_scale,
        .initialThemeMode = light_mode ? guikit::ThemeMode::Light : guikit::ThemeMode::Dark,
        .initialThemePreset = theme_preset,
        .iconAsset = numkit::ide::appIconAssetPath()
    });
    if (syntax_preset.has_value() && *syntax_preset != guikit::SyntaxPreset::Auto) {
        app.SetShellSyntaxPreset(*syntax_preset);
    }

    const bool companion_mode = !ide_endpoint.empty();
    const bool had_session_binding = !connect_endpoint.empty() || companion_mode;

    numkit::ide::EngineSession session;
    session.setWorkspaceStatsScope(numkit::ide::VarStatsScope::None);

    keel::String seed_dir = !initial_dir.empty()
        ? keel::path_normalize(initial_dir.as_ref())
        : (has_saved && !saved_session.working_directory.empty()
               ? keel::path_normalize(saved_session.working_directory.as_ref())
               : keel::String{});
    if (seed_dir.empty() || !keel::fs_is_dir(seed_dir.as_ref())) {
        if (const auto cur = keel::fs_current_dir(); cur.is_ok()) {
            seed_dir = keel::path_normalize(cur.value().as_ref());
        }
    }
    if (!seed_dir.empty() && keel::fs_is_dir(seed_dir.as_ref())) {
        session.setInitialCwd(seed_dir.as_ref());
    }
    if (has_saved && !saved_session.search_paths.empty()) {
        if (had_session_binding) {
            session.syncConfiguredSearchPathsLocal(saved_session.search_paths.as_ref());
        } else {
            session.setConfiguredSearchPaths(saved_session.search_paths.as_ref());
        }
    }

    keel::String active_engine_ep = connect_endpoint.clone();
    if (!active_engine_ep.empty()) {
        keel::discard(session.connect(active_engine_ep.as_ref(), [&app]() {
            app.WakeUp();
        }));
    } else if (!companion_mode) {
        keel::discard(session.start(numkit_exe_hint.as_ref(), [&app]() {
            app.WakeUp();
        }));
    }

    numkit::ide::TerminalView term_view;
    if (has_saved) {
        session.consoleBuffer().SetZoom(saved_session.terminal_zoom);
        term_view.console().setTerminalZoom(saved_session.terminal_zoom);
        term_view.console().setAutoExecuteOnPaste(saved_session.terminal_auto_execute_paste);
        if (!saved_session.recent_working_dirs.empty()) {
            term_view.ownedWorkingDirBar().setRecentDirectories(saved_session.recent_working_dirs.as_ref());
        }
    }
    session.consoleBuffer().RequestFocus();
    keel::f32 last_sent_zoom = session.consoleBuffer().Zoom();

    numkit::ide::IdeCompanionClient companion;
    numkit::ide::IdeCompanionTerminalEchoTracker echo_tracker;
    if (companion_mode) {
        session.setTerminalReplDelegates(
            [&](keel::StringRef code, keel::usize echoed_lines) {
                if (!companion.isConnected()) {
                    echo_tracker.reset();
                    return false;
                }
                const bool was_awaiting_resync = echo_tracker.isAwaitingResync();
                if (!was_awaiting_resync) {
                    echo_tracker.recordLocalSubmit(session.consoleBuffer(), code, echoed_lines);
                }
                if (!companion.sendTerminalEval(code)) {
                    echo_tracker.reset();
                    return false;
                }
                if (was_awaiting_resync) {
                    const keel::u32 seq = echo_tracker.issueResyncSeq();
                    keel::discard(companion.sendTerminalRequestResync(seq));
                } else if (echo_tracker.hasPendingEval()) {
                    session.setExternalExecState(/*busy=*/true, session.isDebugPaused());
                }
                return true;
            },
            [&companion]() {
                return companion.sendTerminalInterrupt();
            },
            [&]() {
                echo_tracker.reset();
                return companion.sendTerminalClear();
            }
        );
        keel::discard(companion.connect(
            ide_endpoint.as_ref(),
            numkit::ide::IdeCompanionRole::Terminal,
            [&app]() {
                app.WakeUp();
            }
        ));
    }

    keel::Array<keel::ChildProcess> spawned_ides{};
    keel::String last_title = keel::String::from("NumKit Terminal");

    const keel::i32 rc = app.Run([&](guikit::Context& ui) {
        keel::usize si = 0u;
        while (si < spawned_ides.size()) {
            auto wr = spawned_ides[si].try_wait();
            if (wr.is_err() || wr.value().has_value()) {
                spawned_ides.swap_remove(si);
            } else {
                ++si;
            }
        }

        if (companion_mode) {
            companion.poll(numkit::ide::IdeCompanionClientCallbacks{
                .on_sync_state = [&](const numkit::ide::IdeCompanionSyncSnapshot& snap) {
                    app.SetShellThemePreset(snap.theme_preset);
                    app.SetShellSyntaxPreset(snap.syntax_preset);
                    app.SetShellScale(snap.ui_scale);
                    term_view.console().setAutoExecuteOnPaste(snap.terminal_auto_execute_paste);
                    if (!snap.recent_dirs.empty()) {
                        term_view.ownedWorkingDirBar().setRecentDirectories(snap.recent_dirs.as_ref());
                    }
                    session.syncConfiguredSearchPathsLocal(snap.user_search_paths.as_ref());
                    if (!snap.cwd.empty() && keel::fs_is_dir(snap.cwd.as_ref())) {
                        session.syncCwdLocal(snap.cwd.as_ref());
                    }
                    if (!snap.engine_endpoint.empty() &&
                        (snap.engine_endpoint != active_engine_ep || !session.isConnected())) {
                        active_engine_ep = snap.engine_endpoint.clone();
                        keel::discard(session.connect(active_engine_ep.as_ref(), [&app]() {
                            app.WakeUp();
                        }));
                    }
                },
                .on_theme_changed = [&](guikit::ThemePreset preset) {
                    app.SetShellThemePreset(preset);
                },
                .on_ui_scale_changed = [&](keel::f32 scale) {
                    app.SetShellScale(scale);
                },
                .on_syntax_changed = [&](guikit::SyntaxPreset preset) {
                    app.SetShellSyntaxPreset(preset);
                },
                .on_terminal_auto_paste_changed = [&](bool enabled) {
                    term_view.console().setAutoExecuteOnPaste(enabled);
                },
                .on_terminal_zoom_changed = [&](keel::f32 zm) {
                    session.consoleBuffer().SetZoom(zm);
                    term_view.console().setTerminalZoom(zm);
                    last_sent_zoom = session.consoleBuffer().Zoom();
                },
                .on_terminal_sync = [&](const numkit::ide::IdeCompanionTerminalSync& sync) {
                    const bool need_resync = numkit::ide::applyTerminalSyncToBuffer(
                        session.consoleBuffer(),
                        sync,
                        &echo_tracker
                    );
                    if (need_resync) {
                        keel::discard(companion.sendTerminalRequestResync(echo_tracker.targetResyncSeq()));
                    }
                    if (sync.full_reset) {
                        term_view.console().setTerminalZoom(session.consoleBuffer().Zoom());
                        last_sent_zoom = session.consoleBuffer().Zoom();
                    }
                    const bool effective_busy = sync.busy ||
                                                echo_tracker.hasPendingEval() ||
                                                echo_tracker.isAwaitingResync();
                    session.setExternalExecState(effective_busy, sync.debug_paused);
                },
                .on_focus_window = [&]() {
                    session.consoleBuffer().RequestFocus();
                    app.Focus();
                },
                .on_cwd_changed = [&](keel::StringRef dir) {
                    if (!dir.empty() && keel::fs_is_dir(dir)) {
                        session.syncCwdLocal(dir);
                    }
                },
                .on_recent_dirs_changed = [&](keel::ArrayRef<keel::String> dirs) {
                    if (!dirs.empty()) {
                        term_view.ownedWorkingDirBar().setRecentDirectories(dirs);
                    }
                },
                .on_user_search_paths_changed = [&](keel::ArrayRef<keel::String> paths) {
                    session.syncConfiguredSearchPathsLocal(paths);
                }
            });
            if (!companion.isConnected() && session.hasTerminalReplDelegate()) {
                echo_tracker.reset();
                session.clearExternalExecState();
                session.setTerminalReplDelegates({}, {}, {});
            }
        }

        session.poll();
        if (!session.isConnected() && echo_tracker.hasPendingEcho()) {
            echo_tracker.reset();
        }

        const keel::String cur_title = term_view.buildWindowTitle(session);
        if (cur_title != last_title) {
            last_title = cur_title.clone();
            app.SetTitle(last_title.as_ref());
        }

        auto loc_click_fn = [&](keel::StringRef file, keel::u32 line, keel::u32 col) {
            app.AllowForegroundTransfer();
            if (companion.isConnected() && companion.sendOpenFile(file, line, col)) {
                return;
            }
            const keel::String ide_exe = discoverSiblingIdeExecutable();
            if (!ide_exe.empty()) {
                const keel::StringRef spawn_argv[3] = {
                    ide_exe.as_ref(),
                    "--open",
                    file
                };
                if (auto child = keel::ChildProcess::spawn(keel::ArrayRef<keel::StringRef>(spawn_argv, 3u)); child.is_ok()) {
                    spawned_ides.push_back(keel::move(child.value()));
                }
            }
        };
        auto restart_fn = [&]() {
            if (companion.isConnected()) {
                keel::discard(companion.sendRequestRestartEngine());
            } else if (!companion_mode || !session.hasTerminalReplDelegate()) {
                keel::discard(session.start(numkit_exe_hint.as_ref(), [&app]() {
                    app.WakeUp();
                }));
            }
        };
        auto auto_paste_fn = [&](bool enabled) {
            if (companion.isConnected()) {
                keel::discard(companion.sendTerminalSetAutoPaste(enabled));
            }
        };
        auto cwd_changed_fn = [&](keel::StringRef new_dir) {
            if (companion.isConnected()) {
                keel::discard(companion.sendCwdVisited(new_dir));
            }
        };

        const bool use_csd = app.IsCustomTitleBar();
        numkit::ide::TerminalViewOptions opts;
        opts.show_title_bar = use_csd;
        opts.bind_to_window = use_csd;
        opts.show_working_dir_bar = true;
        opts.show_disconnected_banner = true;
        opts.window = &app;
        opts.window_metrics_text = app.GetMetrics().GetStatusString();
        opts.on_location_click = keel::FunctionRef<void(keel::StringRef, keel::u32, keel::u32)>(loc_click_fn);
        opts.on_cwd_changed = [&](keel::StringRef new_dir) {
            cwd_changed_fn(new_dir);
        };
        opts.on_auto_execute_changed = keel::FunctionRef<void(bool)>(auto_paste_fn);
        if (companion.isConnected() || !companion_mode || !session.hasTerminalReplDelegate()) {
            opts.on_restart_engine = keel::FunctionRef<void()>(restart_fn);
        }

        term_view.render(ui, session, opts);

        if (companion_mode && companion.isConnected()) {
            const keel::f32 cur_zoom = session.consoleBuffer().Zoom();
            if (keel::abs(cur_zoom - last_sent_zoom) > 0.001f) {
                last_sent_zoom = cur_zoom;
                keel::discard(companion.sendTerminalSetZoom(cur_zoom));
            }
        }
    });

    if (!had_session_binding && !session_path.empty()) {
        numkit::ide::IdeSessionState latest = keel::move(saved_session);
        keel::discard(numkit::ide::loadIdeSessionFromFile(session_path.as_ref(), latest));
        latest.terminal_zoom = term_view.console().terminalZoom();
        latest.terminal_auto_execute_paste = term_view.console().autoExecuteOnPaste();
        if (!session.cwd().empty()) {
            latest.working_directory = keel::path_normalize(session.cwd());
        }
        const auto rec = term_view.ownedWorkingDirBar().recentDirectories();
        if (!rec.empty()) {
            latest.recent_working_dirs.clear();
            latest.recent_working_dirs.reserve(rec.size());
            for (keel::usize i = 0u; i < rec.size(); ++i) {
                latest.recent_working_dirs.push_back(rec[i].clone());
            }
        }
        const auto cfg_paths = session.configuredSearchPaths();
        latest.search_paths.clear();
        latest.search_paths.reserve(cfg_paths.size());
        for (keel::usize i = 0u; i < cfg_paths.size(); ++i) {
            latest.search_paths.push_back(cfg_paths[i].clone());
        }
        keel::discard(numkit::ide::saveIdeSessionToFile(session_path.as_ref(), latest));
    }

    companion.disconnect();
    session.stop();
    return rc;
}
