#include <guikit/native.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/fs.h>
#include <keel/number.h>
#include <keel/optional.h>
#include <keel/process.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_companion.hpp>
#include <numkit/ide/ide_session_state.hpp>
#include <numkit/ide/views/widgets/files_view.hpp>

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

[[nodiscard]] keel::String escapeMatlabSingleQuotesLocal(keel::StringRef s) {
    keel::String out;
    out.reserve(s.size() + 4u);
    for (keel::usize i = 0u; i < s.size(); ++i) {
        if (s[i] == '\'') {
            out.push_back('\'');
            out.push_back('\'');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    keel::String connect_endpoint;
    keel::String ide_endpoint;
    keel::String initial_dir;
    keel::String initial_reveal;
    bool light_mode = false;
    keel::Optional<guikit::ThemePreset> theme_preset = keel::kNullOpt;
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
        } else if (arg == "--reveal" && (i + 1) < arg_count) {
            initial_reveal = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--reveal=")) {
            initial_reveal = keel::String::from(arg.substr(9u));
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
        } else if (arg == "--system-titlebar") {
            custom_title_bar = false;
        }
    }

    numkit::ide::IdeSessionState saved_session{};
    const keel::String session_path = numkit::ide::defaultIdeSessionFilePath();
    const bool has_saved = numkit::ide::loadIdeSessionFromFile(session_path.as_ref(), saved_session);

    if (!theme_preset.has_value()) {
        if (light_mode) {
            theme_preset = guikit::ThemePreset::Light;
        } else if (has_saved) {
            theme_preset = saved_session.theme_preset;
        }
    }

    guikit::MainWindow app({
        .title = "NumKit Files",
        .width = 1040,
        .height = 720,
        .customTitleBar = custom_title_bar,
        .initialThemeMode = light_mode ? guikit::ThemeMode::Light : guikit::ThemeMode::Dark,
        .initialThemePreset = theme_preset
    });

    numkit::ide::EngineSession session;
    session.setWorkspaceStatsScope(numkit::ide::VarStatsScope::None);

    keel::String seed_dir = !initial_dir.empty()
        ? keel::path_normalize(initial_dir.as_ref())
        : (has_saved && !saved_session.working_directory.empty()
               ? keel::path_normalize(saved_session.working_directory.as_ref())
               : keel::String{});
    if ((seed_dir.empty() || !keel::fs_is_dir(seed_dir.as_ref()))) {
        if (const auto cur = keel::fs_current_dir(); cur.is_ok()) {
            seed_dir = keel::path_normalize(cur.value().as_ref());
        }
    }
    if (!seed_dir.empty() && keel::fs_is_dir(seed_dir.as_ref())) {
        session.setInitialCwd(seed_dir.as_ref());
    }

    keel::String active_engine_ep = connect_endpoint.clone();
    const bool had_session_binding = !connect_endpoint.empty() || !ide_endpoint.empty();
    if (!active_engine_ep.empty()) {
        keel::discard(session.connect(active_engine_ep.as_ref(), [&app]() {
            app.WakeUp();
        }));
    }

    numkit::ide::FilesView files_view;
    if (has_saved) {
        files_view.folderPanel().setShowDateModified(saved_session.files_browser.show_date_modified);
        files_view.folderPanel().setShowType(saved_session.files_browser.show_type);
        files_view.folderPanel().setShowSize(saved_session.files_browser.show_size);
        files_view.folderPanel().setShowHiddenFiles(saved_session.files_browser.show_hidden_files);
        files_view.folderPanel().setSortKey(saved_session.files_browser.sort_key);
        files_view.folderPanel().setSortAscending(saved_session.files_browser.sort_ascending);
        files_view.folderPanel().setGroupMode(saved_session.files_browser.group_mode);
        if (!saved_session.recent_working_dirs.empty()) {
            files_view.ownedWorkingDirBar().setRecentDirectories(saved_session.recent_working_dirs.as_ref());
        }
        if (!saved_session.search_paths.empty()) {
            if (had_session_binding) {
                session.syncConfiguredSearchPathsLocal(saved_session.search_paths.as_ref());
            } else {
                session.setConfiguredSearchPaths(saved_session.search_paths.as_ref());
            }
        }
    }
    if (!initial_reveal.empty()) {
        const keel::String norm_rev = keel::path_normalize(initial_reveal.as_ref());
        files_view.revealFile(norm_rev.as_ref(), seed_dir.as_ref());
    }

    numkit::ide::IdeCompanionClient companion;
    session.setSearchPathMutateDelegate([&](keel::StringRef dir, bool is_add, bool include_subfolders) {
        return companion.sendMutateSearchPath(dir, is_add, include_subfolders);
    });
    if (!ide_endpoint.empty()) {
        keel::discard(companion.connect(
            ide_endpoint.as_ref(),
            numkit::ide::IdeCompanionRole::Files,
            [&app]() {
                app.WakeUp();
            }
        ));
    }

    keel::Array<keel::ChildProcess> spawned_ides{};
    keel::String last_title = keel::String::from("NumKit Files");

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

        companion.poll(numkit::ide::IdeCompanionClientCallbacks{
            .on_sync_state = [&](const numkit::ide::IdeCompanionSyncSnapshot& snap) {
                app.SetShellThemePreset(snap.theme_preset);
                if (!snap.recent_dirs.empty()) {
                    files_view.ownedWorkingDirBar().setRecentDirectories(snap.recent_dirs.as_ref());
                }
                session.syncConfiguredSearchPathsLocal(snap.user_search_paths.as_ref());
                if (!snap.engine_endpoint.empty() &&
                    (snap.engine_endpoint != active_engine_ep || !session.isConnected())) {
                    active_engine_ep = snap.engine_endpoint.clone();
                    keel::discard(session.connect(active_engine_ep.as_ref(), [&app]() {
                        app.WakeUp();
                    }));
                    files_view.refresh();
                } else if (snap.engine_endpoint.empty() &&
                           !session.isConnected() &&
                           !snap.cwd.empty() &&
                           keel::fs_is_dir(snap.cwd.as_ref())) {
                    session.setInitialCwd(snap.cwd.as_ref());
                    files_view.refresh();
                }
            },
            .on_theme_changed = [&](guikit::ThemePreset preset) {
                app.SetShellThemePreset(preset);
            },
            .on_fs_mutated = [&](keel::StringRef) {
                files_view.refresh();
            },
            .on_reveal_file = [&](keel::StringRef full_path, keel::StringRef await_root_dir) {
                if (!await_root_dir.empty() &&
                    !session.isConnected() &&
                    keel::fs_is_dir(await_root_dir)) {
                    session.setInitialCwd(await_root_dir);
                }
                files_view.revealFile(full_path, await_root_dir);
            },
            .on_focus_window = [&]() {
                app.Focus();
            },
            .on_cwd_changed = [&](keel::StringRef dir) {
                if (!session.isConnected() && !dir.empty() && keel::fs_is_dir(dir)) {
                    session.setInitialCwd(dir);
                    files_view.refresh();
                }
            },
            .on_recent_dirs_changed = [&](keel::ArrayRef<keel::String> dirs) {
                if (!dirs.empty()) {
                    files_view.ownedWorkingDirBar().setRecentDirectories(dirs);
                }
            },
            .on_user_search_paths_changed = [&](keel::ArrayRef<keel::String> paths) {
                session.syncConfiguredSearchPathsLocal(paths);
            }
        });

        session.poll();

        const keel::String cur_title = files_view.buildWindowTitle(session);
        if (cur_title != last_title) {
            last_title = cur_title.clone();
            app.SetTitle(last_title.as_ref());
        }

        auto on_fs_mutated_fn = [&]() {
            keel::discard(companion.sendFsMutated(session.cwd()));
        };
        auto on_restart_fn = [&]() {
            keel::discard(companion.sendRequestRestartEngine());
        };

        const bool use_csd = app.IsCustomTitleBar();
        numkit::ide::FilesViewOptions opts;
        opts.show_title_bar = use_csd;
        opts.bind_to_window = use_csd;
        opts.show_disconnected_banner = had_session_binding;
        opts.window = &app;
        opts.on_open_file = [&](keel::StringRef full_path) {
            app.AllowForegroundTransfer();
            if (companion.sendOpenFile(full_path)) {
                return;
            }
            const keel::String ide_exe = discoverSiblingIdeExecutable();
            if (!ide_exe.empty()) {
                const keel::StringRef spawn_argv[3] = {
                    ide_exe.as_ref(),
                    "--open",
                    full_path
                };
                if (auto child = keel::ChildProcess::spawn(keel::ArrayRef<keel::StringRef>(spawn_argv, 3u)); child.is_ok()) {
                    spawned_ides.push_back(keel::move(child.value()));
                }
            }
        };
        opts.on_run_script = [&](keel::StringRef full_path) {
            app.AllowForegroundTransfer();
            if (companion.sendRunScript(full_path)) {
                return;
            }
            if (session.isConnected()) {
                const keel::String esc = escapeMatlabSingleQuotesLocal(full_path);
                keel::discard(session.eval(
                    keel::format("run('{}');", esc).as_ref(),
                    false,
                    keel::path_dirname(full_path),
                    full_path
                ));
            }
        };
        opts.on_cwd_changed = [&](keel::StringRef new_dir) {
            keel::discard(companion.sendCwdVisited(new_dir));
        };
        opts.on_fs_mutated = keel::FunctionRef<void()>(on_fs_mutated_fn);
        if (companion.isConnected()) {
            opts.on_restart_engine = keel::FunctionRef<void()>(on_restart_fn);
        }

        files_view.render(ui, session, opts);
    });

    if (!had_session_binding && !session_path.empty()) {
        numkit::ide::IdeSessionState latest = keel::move(saved_session);
        keel::discard(numkit::ide::loadIdeSessionFromFile(session_path.as_ref(), latest));
        latest.files_browser.show_date_modified = files_view.folderPanel().showDateModified();
        latest.files_browser.show_type = files_view.folderPanel().showType();
        latest.files_browser.show_size = files_view.folderPanel().showSize();
        latest.files_browser.show_hidden_files = files_view.folderPanel().showHiddenFiles();
        latest.files_browser.sort_key = files_view.folderPanel().sortKey();
        latest.files_browser.sort_ascending = files_view.folderPanel().sortAscending();
        latest.files_browser.group_mode = files_view.folderPanel().groupMode();
        if (!session.cwd().empty()) {
            latest.working_directory = keel::path_normalize(session.cwd());
        } else if (!files_view.folderPanel().displayedPath().empty()) {
            latest.working_directory = keel::path_normalize(files_view.folderPanel().displayedPath());
        }
        const auto rec = files_view.ownedWorkingDirBar().recentDirectories();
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
