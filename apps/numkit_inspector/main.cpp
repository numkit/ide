#include <guikit/native.hpp>
#include <keel/core.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/value_formatter.hpp>
#include <numkit/ide/views/widgets/variable_inspector_view.hpp>

int main(int argc, char* argv[]) {
    keel::String connect_endpoint;
    keel::String initial_var;
    keel::String initial_path_raw;
    bool light_mode = false;
    bool custom_title_bar = true;

    const keel::i32 arg_count = keel::as<keel::i32>(argc);
    for (keel::i32 i = 1; i < arg_count; ++i) {
        const keel::StringRef arg(argv[i]);
        if (arg == "--connect" && (i + 1) < arg_count) {
            connect_endpoint = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--connect=")) {
            connect_endpoint = keel::String::from(arg.substr(10u));
        } else if (arg == "--var" && (i + 1) < arg_count) {
            initial_var = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--var=")) {
            initial_var = keel::String::from(arg.substr(6u));
        } else if (arg == "--path" && (i + 1) < arg_count) {
            initial_path_raw = keel::String::from(argv[++i]);
        } else if (arg.starts_with("--path=")) {
            initial_path_raw = keel::String::from(arg.substr(7u));
        } else if (arg == "--light") {
            light_mode = true;
        } else if (arg == "--system-titlebar") {
            custom_title_bar = false;
        }
    }

    const keel::Array<numkit::ide::InspectStep> initial_path =
        numkit::ide::decodeInspectPath(initial_path_raw.as_ref());

    keel::String init_title = initial_var.empty()
        ? keel::String::from("NumKit Inspector")
        : keel::format("Inspector {}", numkit::ide::formatInspectTargetTitle(initial_var.as_ref(), initial_path.as_ref()));

    guikit::MainWindow app({
        .title = init_title.as_ref(),
        .width = 1040,
        .height = 720,
        .customTitleBar = custom_title_bar,
        .initialThemeMode = light_mode ? guikit::ThemeMode::Light : guikit::ThemeMode::Dark
    });

    numkit::ide::EngineSession session;
    if (!connect_endpoint.empty()) {
        (void)session.connect(connect_endpoint.as_ref(), [&app]() {
            app.WakeUp();
        });
    }

    numkit::ide::VariableInspectorView inspector;
    if (!initial_var.empty()) {
        inspector.openVariable(initial_var.as_ref(), initial_path.as_ref());
    }

    keel::String last_title = init_title.clone();

    const keel::i32 rc = app.Run([&](guikit::Context& ui) {
        session.poll();

        const keel::String cur_title = inspector.buildWindowTitle();
        if (cur_title != last_title) {
            last_title = cur_title.clone();
            app.SetTitle(last_title.as_ref());
        }

        const bool use_csd = app.IsCustomTitleBar();
        numkit::ide::InspectorViewOptions opts;
        opts.show_title_bar = use_csd;
        opts.bind_to_window = use_csd;
        opts.show_var_switcher = true;
        opts.can_escape_close = false;
        inspector.render(ui, session, opts);
    });

    session.stop();
    return rc;
}
