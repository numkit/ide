#include <guikit/native.hpp>
#include <keel/core.h>
#include <keel/number.h>
#include <keel/optional.h>
#include <keel/string.h>
#include <numkit/ide/ide_app.hpp>

int main(int argc, char* argv[]) {
    keel::String exe_hint;
    bool light_mode = false;
    keel::Optional<guikit::ThemePreset> theme_preset = keel::kNullOpt;
    bool custom_title_bar = true;

    const keel::i32 arg_count = keel::as<keel::i32>(argc);
    for (keel::i32 i = 1; i < arg_count; ++i) {
        const keel::StringRef arg(argv[i]);
        if (arg == "--numkit-exe" && (i + 1) < arg_count) {
            exe_hint = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--numkit-exe=")) {
            exe_hint = keel::String::from(arg.substr(13u));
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

    if (!theme_preset.has_value() && light_mode) {
        theme_preset = guikit::ThemePreset::Light;
    }

    guikit::MainWindow app({
        .title = "NumKit IDE",
        .width = 1440,
        .height = 860,
        .customTitleBar = custom_title_bar,
        .initialThemeMode = light_mode ? guikit::ThemeMode::Light : guikit::ThemeMode::Dark,
        .initialThemePreset = theme_preset
    });

    numkit::ide::IdeApp ide;
    (void)ide.startEngine(exe_hint.as_ref(), [&app]() {
        app.WakeUp();
    });

    return app.Run([&](guikit::Context& ui) {
        ide.render(ui, &app, guikit::native::GetBackendSummary());
    });
}
