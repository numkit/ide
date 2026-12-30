#include <guikit/native.hpp>
#include <guikit/webview.hpp>
#include <keel/core.h>
#include <keel/number.h>
#include <keel/optional.h>
#include <keel/string.h>
#include <numkit/ide/app_branding.hpp>
#include <numkit/ide/ide_app.hpp>
#include <numkit/ide/ide_session_state.hpp>

int main(int argc, char* argv[]) {
    keel::String exe_hint;
    keel::Array<keel::String> cli_open_files{};
    bool cli_light_mode = false;
    keel::Optional<guikit::ThemePreset> cli_theme_preset = keel::kNullOpt;
    keel::Optional<keel::f32> cli_scale = keel::kNullOpt;
    bool custom_title_bar = true;

    const keel::i32 arg_count = keel::as<keel::i32>(argc);
    for (keel::i32 i = 1; i < arg_count; ++i) {
        const keel::StringRef arg(argv[i]);
        if (arg == "--numkit-exe" && (i + 1) < arg_count) {
            exe_hint = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--numkit-exe=")) {
            exe_hint = keel::String::from(arg.substr(13u));
        } else if (arg == "--open" && (i + 1) < arg_count) {
            cli_open_files.push_back(keel::String::from(argv[++i]));
        } else if (arg.starts_with("--open=")) {
            cli_open_files.push_back(keel::String::from(arg.substr(7u)));
        } else if (arg == "--theme" && (i + 1) < arg_count) {
            const auto parsed = keel::parse_u64(keel::StringRef(argv[++i]));
            if (parsed.is_ok() && parsed.value() < guikit::kThemePresetCount) {
                cli_theme_preset = keel::from_underlying<guikit::ThemePreset>(parsed.value());
            }
        } else if (arg.starts_with("--theme=")) {
            const auto parsed = keel::parse_u64(arg.substr(8u));
            if (parsed.is_ok() && parsed.value() < guikit::kThemePresetCount) {
                cli_theme_preset = keel::from_underlying<guikit::ThemePreset>(parsed.value());
            }
        } else if (arg == "--light") {
            cli_light_mode = true;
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
        } else if (!arg.empty() && arg[0u] != '-') {
            cli_open_files.push_back(keel::String::from(arg));
        }
    }

    if (!cli_theme_preset.has_value() && cli_light_mode) {
        cli_theme_preset = guikit::ThemePreset::Light;
    }

    const keel::String session_path = numkit::ide::defaultIdeSessionFilePath();
    numkit::ide::IdeSessionState saved_session{};
    const bool has_saved_session = numkit::ide::loadIdeSessionFromFile(session_path.as_ref(), saved_session);

    const guikit::ThemePreset initial_theme_preset = cli_theme_preset.has_value()
        ? *cli_theme_preset
        : (has_saved_session ? saved_session.theme_preset : guikit::ThemePreset::Dark);

    guikit::MainWindowConfig win_cfg{};
    win_cfg.title = "NumKit IDE";
    win_cfg.width = has_saved_session ? saved_session.window_width : 1440;
    win_cfg.height = has_saved_session ? saved_session.window_height : 860;
    win_cfg.maximized = has_saved_session && saved_session.window_maximized;
    win_cfg.customTitleBar = custom_title_bar;
    win_cfg.initialScale = cli_scale.has_value()
        ? *cli_scale
        : (has_saved_session ? saved_session.ui_scale : 1.0f);
    win_cfg.initialThemePreset = initial_theme_preset;
    win_cfg.iconAsset = numkit::ide::appIconAssetPath();

    guikit::MainWindow app(keel::move(win_cfg));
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
    if (has_saved_session && saved_session.syntax_preset != guikit::SyntaxPreset::Auto) {
        app.SetShellSyntaxPreset(saved_session.syntax_preset);
    }

    numkit::ide::IdeApp ide;
    if (has_saved_session) {
        if (cli_theme_preset.has_value()) {
            saved_session.theme_preset = *cli_theme_preset;
        }
        if (cli_scale.has_value()) {
            saved_session.ui_scale = *cli_scale;
        }
        ide.applySessionState(saved_session);
    } else if (cli_scale.has_value()) {
        ide.setUiScale(*cli_scale);
    }
    for (keel::usize fi = 0u; fi < cli_open_files.size(); ++fi) {
        keel::discard(ide.openFile(cli_open_files[fi].as_ref()));
    }
    ide.setSessionFilePath(session_path.as_ref());

    keel::discard(ide.startEngine(exe_hint.as_ref(), [&app]() {
        app.WakeUp();
    }));

    bool html_host_bound = (html_provider && app.GetPlatformWindow() != nullptr);
    const keel::i32 exit_code = app.Run([&](guikit::Context& ui) {
        if (html_provider) {
            if (!html_host_bound && app.GetPlatformWindow() != nullptr) {
                html_provider->BindHostWindow(app.GetPlatformWindow()->GetNativeWindowHandle());
                html_host_bound = true;
            }
            html_provider->Tick();
            if (html_provider->HasPendingFrames()) {
                ui.RequestRepaint(2);
            }
        }
        ide.render(ui, &app);
    });
    if (html_provider) {
        html_provider->SetWakeCallback({});
    }
    guikit::SetDefaultHtmlSurfaceProvider(nullptr);
    keel::discard(ide.saveSessionState(&app));
    return exit_code;
}
