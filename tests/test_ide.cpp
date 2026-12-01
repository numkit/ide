#include <guikit/testing/test_driver.hpp>
#include <keel/core.h>
#include <keel/fs.h>
#include <keel/io.h>
#include <keel/process.h>
#include <keel/time.h>
#include <numkit/ide/ide_app.hpp>

using namespace numkit::ide;

namespace {

keel::i32 g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            keel::eprintln("[FAIL] {} ({}:{})", #cond, __FILE__, __LINE__);      \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

template <typename Pred>
bool pumpUntil(
    guikit::TestDriver& drv,
    IdeApp& app,
    Pred&& pred,
    keel::u64 timeout_ms = 5000ULL
) {
    const keel::u64 deadline = keel::monotonic_ms() + timeout_ms;
    for (;;) {
        app.session().poll();
        drv.StepFrame();
        if (pred()) {
            drv.Settle(2u);
            return true;
        }
        if (keel::monotonic_ms() >= deadline) {
            return false;
        }
        keel::sleep_ms(2ULL);
    }
}

[[nodiscard]] keel::String findTestNumkitExe() {
    keel::String exe = EngineSession::discoverNumkitExecutable();
    if (!exe.empty()) {
        return exe;
    }
    const keel::String exe_name = keel::format("numkit{}", keel::process_exe_extension());
    if (const auto exe_dir = keel::fs_exe_dir(); exe_dir.is_ok()) {
        keel::String candidate = keel::path_join(
            *exe_dir, "../../../numkit/build/Release", exe_name.as_ref());
        if (keel::fs_exists(candidate)) {
            return candidate;
        }
    }
    return {};
}

} // namespace

int main() {
    keel::println("[RUN] test_ide: launching headless IdeApp + child numkit.exe...");

    const keel::String numkit_exe = findTestNumkitExe();
    CHECK(!numkit_exe.empty());
    if (numkit_exe.empty()) {
        keel::eprintln("[FAIL] Could not locate numkit executable for test_ide");
        return 1;
    }

    IdeApp app;
    const bool started = app.startEngine(numkit_exe.as_ref());
    CHECK(started);
    CHECK(app.session().isConnected());
    if (!started || !app.session().isConnected()) {
        return 1;
    }

    guikit::TestDriver drv({1360.0f, 840.0f});
    drv.Mount([&app](guikit::Context& ui) {
        app.render(ui, nullptr, "TestDriver");
    }, 2u);

    // ── Test 1: Evaluate setup script & verify Workspace List + Cards ───────
    (void)app.session().eval(
        "M = reshape(1:5000, 100, 50);\n"
        "V3 = reshape(1:60, 4, 5, 3);\n"
        "s.meta = 'ok';\n"
        "s.arr(1).mat = reshape(1:64, 8, 8);\n"
        "s.arr(2).mat = reshape(101:164, 8, 8);\n"
        "c = {42, 'hello'; [1 2 3], true};\n"
    );
    CHECK(pumpUntil(drv, app, [&]() {
        return !app.session().isBusy() && app.session().workspaceGeneration() >= 2u;
    }));
    CHECK(drv.ContainsText("M"));
    CHECK(drv.ContainsText("100x50"));
    CHECK(drv.ContainsText("V3"));
    CHECK(drv.ContainsText("s"));
    CHECK(drv.ContainsText("c"));

    app.workspacePanel().setViewMode(1); // Cards
    drv.Settle(2u);
    CHECK(drv.ContainsText("100x50"));
    app.workspacePanel().setViewMode(0); // Back to List
    drv.Settle(2u);

    // ── Test 2: MatrixGrid tile streaming, scrolling, heatmap & mutation ────
    app.inspectorPanel().openVariable("M");
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.inspectorPanel().activeDocument();
        return doc && doc->has_data && drv.Exists("1") && drv.Exists("101");
    }));

    // Scroll MatrixGrid to bottom-right around row 95, col 48 -> M(100, 50) = 5000
    {
        InspectorDocument* doc = app.inspectorPanel().activeDocument();
        CHECK(doc != nullptr);
        if (doc) {
            doc->matrix_state.scroll_row = 85.0;
            doc->matrix_state.scroll_col = 45.0;
            doc->matrix_state.heatmap = true;
        }
    }
    CHECK(pumpUntil(drv, app, [&]() {
        return drv.Exists("5000");
    }));

    // Scroll back to origin and mutate M(1,1) = 777
    {
        InspectorDocument* doc = app.inspectorPanel().activeDocument();
        if (doc) {
            doc->matrix_state.scroll_row = 0.0;
            doc->matrix_state.scroll_col = 0.0;
            doc->matrix_state.heatmap = false;
        }
    }
    MutateVarRequest mcell;
    mcell.kind = MutateKind::SetCellExpr;
    mcell.root_name = keel::String::from("M");
    mcell.row = 0u;
    mcell.col = 0u;
    mcell.new_name = keel::String::from("777");
    bool mut_done = false;
    bool mut_ok = false;
    (void)app.session().mutateVar(mcell, [&](keel::u32, MutateVarResponse mr) {
        mut_done = true;
        mut_ok = mr.ok;
    });
    CHECK(pumpUntil(drv, app, [&]() {
        return mut_done && drv.Exists("777");
    }));
    CHECK(mut_ok);

    // ── Test 3: 3D Array Slice Pager & Per-Page Stats ───────────────────────
    app.inspectorPanel().openVariable("V3");
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.inspectorPanel().activeDocument();
        return doc && doc->has_data && doc->inspect_data.self_meta.dims.size() == 3u;
    }));
    {
        InspectorDocument* doc = app.inspectorPanel().activeDocument();
        if (doc) {
            doc->matrix_state.current_page = 1u; // Slice 2 -> 21..40
        }
    }
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.inspectorPanel().activeDocument();
        return doc && doc->matrix_state.stats_fetched_page == 1u &&
               drv.ContainsText("Slice (:,:,2) / 3") &&
               drv.Exists("21") && drv.Exists("40");
    }));

    // ── Test 4: Struct Drill-In + Breadcrumb + StructAddField Mutation ──────
    app.inspectorPanel().openVariable("s");
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.inspectorPanel().activeDocument();
        return doc && doc->has_data && doc->inspect_data.node_kind == InspectNodeKind::StructScalar;
    }));
    CHECK(drv.ContainsText("meta"));
    CHECK(drv.ContainsText("arr"));

    InspectStep drill_path[3];
    drill_path[0].kind = StepKind::Field;
    drill_path[0].field_name = keel::String::from("arr");
    drill_path[1].kind = StepKind::StructElem;
    drill_path[1].index = 1u; // (2)
    drill_path[2].kind = StepKind::Field;
    drill_path[2].field_name = keel::String::from("mat");
    app.inspectorPanel().openVariable("s", keel::ArrayRef<InspectStep>(drill_path, 3u));
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.inspectorPanel().activeDocument();
        return doc && doc->has_data && doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar &&
               drv.Exists("101") && drv.Exists("109");
    }));

    // Navigate back to root 's' via Breadcrumb click on "s" (rendered after Workspace & TabBar)
    const keel::usize s_count = drv.CountText("s");
    CHECK(s_count >= 1u);
    if (s_count >= 1u) {
        CHECK(drv.Click("s", s_count - 1u));
    }
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.inspectorPanel().activeDocument();
        return doc && doc->has_data && doc->path.empty() &&
               doc->inspect_data.node_kind == InspectNodeKind::StructScalar;
    }));

    MutateVarRequest add_field;
    add_field.kind = MutateKind::StructAddField;
    add_field.root_name = keel::String::from("s");
    add_field.new_name = keel::String::from("extra");
    bool add_done = false;
    bool add_ok = false;
    (void)app.session().mutateVar(add_field, [&](keel::u32, MutateVarResponse mr) {
        add_done = true;
        add_ok = mr.ok;
    });
    CHECK(pumpUntil(drv, app, [&]() {
        return add_done && drv.ContainsText("extra");
    }));
    CHECK(add_ok);

    // ── Test 5: Live Cancel of Infinite Loop & Clean Recovery ───────────────
    (void)app.session().eval("while true; end");
    CHECK(app.session().isBusy());
    keel::sleep_ms(20ULL);
    app.session().cancelEval();
    CHECK(pumpUntil(drv, app, [&]() {
        return !app.session().isBusy();
    }));

    (void)app.session().eval("ok_after = 99;");
    CHECK(pumpUntil(drv, app, [&]() {
        return !app.session().isBusy() && drv.ContainsText("ok_after");
    }));

    // ── Test 6: Current Folder, Live Syntax Check & Step Debugger ───────────
    auto dir_res = keel::fs_create_temp_dir("nk_ide_test_");
    CHECK(dir_res.is_ok());
    if (dir_res.is_ok()) {
        const keel::String tmp_dir = keel::path_normalize(dir_res.value());
        const keel::String helper_path = keel::path_join(tmp_dir.as_ref(), "helper_scale.m");
        const keel::String run_path = keel::path_join(tmp_dir.as_ref(), "run_demo.m");

        CHECK(keel::fs_write_text(
            helper_path.as_ref(),
            "function y = helper_scale(x)\n"
            "    t = x * 2;\n"
            "    y = t + 1;\n"
            "end\n"
        ).is_ok());
        CHECK(keel::fs_write_text(
            run_path.as_ref(),
            "A = 10;\n"
            "B = helper_scale(A);\n"
        ).is_ok());

        keel::String escaped_dir;
        for (keel::usize i = 0u; i < tmp_dir.size(); ++i) {
            if (tmp_dir[i] == '\'') {
                escaped_dir.append("''");
            } else {
                const char ch[2] = {tmp_dir[i], '\0'};
                escaped_dir.append(ch);
            }
        }
        (void)app.session().eval(keel::format("cd('{}');", escaped_dir), true);
        CHECK(pumpUntil(drv, app, [&]() {
            return keel::path_normalize(app.session().cwd()) == tmp_dir &&
                   drv.Exists("run_demo.m") && drv.Exists("helper_scale.m");
        }));

        // Debounced live syntax check on unsaved editor tab
        app.editorPanel().newUntitled("x = [1 2;");
        CHECK(pumpUntil(drv, app, [&]() {
            const ScriptDocument* doc = app.editorPanel().activeDocument();
            return doc && doc->syntax_checked_revision == doc->last_edit_revision &&
                   !doc->diagnostics.empty() && drv.ContainsText("error(s)");
        }));
        app.editorPanel().closeDocument(static_cast<keel::usize>(app.editorPanel().activeIndex()));

        // Open script, set breakpoint on line 2, run under debugger
        CHECK(app.editorPanel().openFile(run_path.as_ref()));
        if (ScriptDocument* doc = app.editorPanel().activeDocument()) {
            doc->breakpoints.push_back(2u);
        }
        app.editorPanel().runActiveScript(app.session(), false);
        CHECK(pumpUntil(drv, app, [&]() {
            return app.session().isDebugPaused() &&
                   app.session().debugState().line == 2u &&
                   drv.Exists("K>>");
        }));

        // StepInto -> inside helper_scale
        app.session().debugStep({.action = WireDebugAction::StepInto});
        CHECK(pumpUntil(drv, app, [&]() {
            return app.session().isDebugPaused() &&
                   app.session().debugState().frames.size() >= 2u;
        }));

        // StepOver -> executes `t = x * 2;`, pauses on line 3 (`y = t + 1;`)
        app.session().debugStep({.action = WireDebugAction::StepOver});
        CHECK(pumpUntil(drv, app, [&]() {
            return app.session().isDebugPaused() &&
                   app.session().debugState().line == 3u &&
                   drv.ContainsText("20");
        }));

        // Select caller frame (index 1) -> sees A = 10
        (void)app.session().debugSelectFrame(1u);
        CHECK(pumpUntil(drv, app, [&]() {
            return app.session().isDebugPaused() &&
                   app.session().debugState().selected_depth == 1u &&
                   drv.Exists("A");
        }));

        // Continue -> completes script, B = 21 appears in base workspace
        app.session().debugStep({.action = WireDebugAction::Continue});
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isDebugPaused() && !app.session().isBusy() &&
                   drv.Exists("B") && drv.Exists(">>");
        }));

        app.session().stop();
        (void)keel::fs_remove_all(tmp_dir.as_ref());
    } else {
        app.session().stop();
    }

    CHECK(!app.session().isConnected());

    if (g_failures == 0) {
        keel::println("[PASS] test_ide: all 6 end-to-end IDE integration scenarios passed.");
        return 0;
    }
    keel::eprintln("[FAIL] test_ide: {} assertion(s) failed.", g_failures);
    return 1;
}
