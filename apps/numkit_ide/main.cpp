#include <guikit/native.hpp>
#include <keel/core.h>
#include <keel/string.h>
#include <numkit/ide/ide_app.hpp>

int main(int argc, char* argv[]) {
    keel::String exe_hint;
    bool light_mode = false;
    bool custom_title_bar = true;

    const keel::i32 arg_count = keel::as<keel::i32>(argc);
    for (keel::i32 i = 1; i < arg_count; ++i) {
        const keel::StringRef arg(argv[i]);
        if (arg == "--numkit-exe" && (i + 1) < arg_count) {
            exe_hint = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--numkit-exe=")) {
            exe_hint = keel::String::from(arg.substr(13u));
        } else if (arg == "--light") {
            light_mode = true;
        } else if (arg == "--system-titlebar") {
            custom_title_bar = false;
        }
    }

    guikit::MainWindow app({
        .title = "NumKit IDE",
        .width = 1440,
        .height = 860,
        .customTitleBar = custom_title_bar,
        .initialThemeMode = light_mode ? guikit::ThemeMode::Light : guikit::ThemeMode::Dark
    });

    numkit::ide::IdeApp ide;
    (void)ide.startEngine(exe_hint.as_ref(), [&app]() {
        app.WakeUp();
    });

    return app.Run([&](guikit::Context& ui) {
        ide.render(ui, &app, guikit::native::GetBackendSummary());
    });
}
