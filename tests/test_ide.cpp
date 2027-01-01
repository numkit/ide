#include <guikit/backend/i_html_surface_provider.hpp>
#include <guikit/backend/null_canvas.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/core/assets.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/overlays/toast.hpp>
#include <guikit/testing/test_driver.hpp>
#include <guikit/text/text_util.hpp>
#include <keel/core.h>
#include <keel/env.h>
#include <keel/fs.h>
#include <keel/http.h>
#include <keel/io.h>
#include <keel/json.h>
#include <keel/memory.h>
#include <keel/memory_diag.h>
#include <keel/smart_ptr.h>
#include <keel/process.h>
#include <keel/time.h>
#include <keel/utf8.h>
#include <numkit/ide/app_branding.hpp>
#include <numkit/ide/engine_inspect_source.hpp>
#include <numkit/ide/ide_app.hpp>
#include <numkit/ide/views/modals/modal_surface_host.hpp>
#include <guikit/plot.hpp>
#include <numkit/ide/views/widgets/figure/figures_view.hpp>
#include <numkit/ide/views/widgets/figure/html_fallback_server.hpp>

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
    if (!keel::env_has("KEEL_MEM_DIAG")) {
        keel::MemoryDiagConfig diag_cfg{};
        diag_cfg.mode = keel::MemoryDiagMode::FullVerify;
        diag_cfg.capture_callstacks = false;
        diag_cfg.report_leaks_at_exit = false;
        keel::configure_memory_diagnostics(diag_cfg);
    }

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

    // ── Test 1: Evaluate setup script & verify Workspace Table ──────────────
    keel::discard(app.session().eval(
        "M = reshape(1:5000, 100, 50);\n"
        "V3 = reshape(1:60, 4, 5, 3);\n"
        "s.meta = 'ok';\n"
        "s.arr(1).mat = reshape(1:64, 8, 8);\n"
        "s.arr(2).mat = reshape(101:164, 8, 8);\n"
        "c = {42, 'hello'; [1 2 3], true};\n"
    ));
    CHECK(pumpUntil(drv, app, [&]() {
        return !app.session().isBusy() && app.session().workspaceGeneration() >= 2u;
    }));
    CHECK(drv.ContainsText("M"));
    CHECK(drv.ContainsText("100x50"));
    CHECK(drv.ContainsText("V3"));
    CHECK(drv.ContainsText("s"));
    CHECK(drv.ContainsText("c"));
    CHECK(!drv.Exists("Cards"));
    CHECK(!drv.Exists("Sort: Name"));
    CHECK(!drv.Exists("Columns"));
    CHECK(!drv.Exists("Clear"));

    // Verify unified IDE typography & narrow right-dock Figures Preview layout
    {
        auto findFontSize = [&](keel::StringRef exact) -> keel::f32 {
            for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                if (ft.Text() == exact) return ft.fontSize;
            }
            return 0.0f;
        };
        auto findSubstrFontSize = [&](keel::StringRef sub) -> keel::f32 {
            for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                if (ft.Text().find(sub) != keel::StringRef::npos) return ft.fontSize;
            }
            return 0.0f;
        };

        // Workspace Table cells & Filter inputs match compact Sm typography (11px)
        const keel::f32 ws_cell_fs = findFontSize("100x50");
        const keel::f32 ws_filter_fs = findFontSize("Filter variables...");
        const keel::f32 cf_filter_fs = findFontSize("Filter files...");
        CHECK(keel::abs(ws_cell_fs - 11.0f) < 0.05f);
        CHECK(keel::abs(ws_filter_fs - cf_filter_fs) < 0.05f);
        CHECK(keel::abs(drv.GetBounds("Filter files...").h - drv.GetBounds("Filter variables...").h) < 1.5f);

        // Current Folder TreeView items inherit Sm typography (11px, never 14px Md)
        for (const guikit::FoundText& ft : drv.RenderedTexts()) {
            if (ft.Text() == "CMakeLists.txt" || ft.Text() == "src" || ft.Text() == "tests") {
                CHECK(keel::abs(ft.fontSize - 11.0f) < 0.05f);
            }
        }

        // Script Editor & Command Window share identical 12px base code font at 100% zoom
        const keel::f32 editor_fs = findSubstrFontSize("magic");
        const keel::f32 console_fs = findSubstrFontSize(">>");
        CHECK(keel::abs(editor_fs - 12.0f) < 0.05f);
        CHECK(keel::abs(console_fs - 12.0f) < 0.05f);

        // Figures Preview empty state wraps cleanly without "..." truncation & controls fit viewport at UiSize::Sm
        CHECK(drv.Exists("1x"));
        CHECK(drv.Exists("16:9"));
        CHECK(keel::abs(findFontSize("1x") - 11.0f) < 0.05f);
        CHECK(keel::abs(findFontSize("16:9") - 11.0f) < 0.05f);
        CHECK(drv.ContainsText("No open figures"));
        CHECK(drv.GetBounds("16:9").Right() < 1360.0f);
    }

    // Verify Workspace column header LMB sorting & RMB header context menu (column toggles + reset)
    {
        // Both Current Folder and Workspace display persistent "Name" sticky headers
        CHECK(drv.CountText("Name") >= 2u);
        const guikit::Rect size_hdr_r = drv.GetBounds("Size");
        guikit::Rect name_hdr_r{};
        for (keel::usize ni = 0u; ni < drv.CountText("Name"); ++ni) {
            const guikit::Rect cand = drv.GetBounds("Name", ni);
            if (keel::abs(cand.Center().y - size_hdr_r.Center().y) < 6.0f) {
                name_hdr_r = cand;
                break;
            }
        }
        CHECK(name_hdr_r.w > 1.0f && size_hdr_r.w > 1.0f);
        CHECK(app.workspacePanel().sortKey() == WorkspacePanel::SortKey::Name);
        CHECK(app.workspacePanel().sortAscending());

        // Left-click "Size" column header -> sort by Size ascending, click again -> descending
        drv.Click(size_hdr_r.Center());
        drv.Settle(2u);
        CHECK(app.workspacePanel().sortKey() == WorkspacePanel::SortKey::Size);
        CHECK(app.workspacePanel().sortAscending());
        drv.Click(size_hdr_r.Center());
        drv.Settle(2u);
        CHECK(app.workspacePanel().sortKey() == WorkspacePanel::SortKey::Size);
        CHECK(!app.workspacePanel().sortAscending());

        // Left-click "Name" column header -> restore Name ascending
        drv.Click(name_hdr_r.Center());
        drv.Settle(2u);
        CHECK(app.workspacePanel().sortKey() == WorkspacePanel::SortKey::Name);
        CHECK(app.workspacePanel().sortAscending());

        // Right-click sticky header -> opens column chooser + Statistics + Sort By + Reset Default Columns
        CHECK(drv.Exists("Value"));
        drv.RightClick(name_hdr_r.Center());
        drv.Settle(2u);
        CHECK(drv.Exists("Bytes"));
        CHECK(drv.Exists("Statistics"));
        CHECK(drv.Exists("Sort By"));
        CHECK(drv.Exists("Reset Default Columns"));

        // Toggle "Value" column OFF first (before opening submenus that overlap narrow dock pane)
        const keel::usize val_cnt = drv.CountText("Value");
        CHECK(val_cnt >= 2u);
        drv.Click(drv.GetBounds("Value", val_cnt - 1u).Center());
        drv.Settle(2u);

        // Hover "Statistics" submenu -> verify all 9 statistics (Min, Max, Range, Mean, Median, Mode, Var, Std, N)
        CHECK(drv.MoveTo("Statistics"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Exists("Min"));
        CHECK(drv.Exists("Max"));
        CHECK(drv.Exists("Range"));
        CHECK(drv.Exists("Mean"));
        CHECK(drv.Exists("Median"));
        CHECK(drv.Exists("Mode"));
        CHECK(drv.Exists("Var"));
        CHECK(drv.Exists("Std"));
        CHECK(drv.Exists("N"));

        // Close submenu + root menu with Escape -> verify "Value" column is now hidden
        drv.GetContext().OnKeyDown(guikit::Key::Escape);
        drv.Settle(2u);
        if (drv.GetContext().GetOpenPopupId().IsValid()) {
            drv.GetContext().OnKeyDown(guikit::Key::Escape);
            drv.Settle(2u);
        }
        CHECK(!drv.Exists("Value"));

        // Right-click sticky header again -> "Reset Default Columns" restores "Value" column
        drv.RightClick(name_hdr_r.Center());
        drv.Settle(2u);
        CHECK(drv.Click("Reset Default Columns"));
        drv.Settle(2u);
        CHECK(drv.Exists("Value"));
    }

    // Double-clicking a Workspace row in ANY column (Name, Value, Size, etc.) must open the Variable Inspector modal
    {
        const guikit::Rect m_size_r = drv.GetBounds("100x50");
        guikit::Rect m_name_r{};
        for (keel::usize mi = 0u; mi < drv.CountText("M"); ++mi) {
            const guikit::Rect cand = drv.GetBounds("M", mi);
            if (cand.x < m_size_r.x && keel::abs(cand.Center().y - m_size_r.Center().y) < 6.0f) {
                m_name_r = cand;
                break;
            }
        }
        CHECK(m_name_r.w > 1.0f && m_size_r.w > 1.0f);
        auto dblClickWorkspace = [&](guikit::Vec2 pt) {
            drv.GetContext().AdvanceTime(0.6);
            drv.GetContext().OnMouseMove(pt);
            drv.StepFrame();
            drv.GetContext().OnMouseDown(guikit::MouseButton::Left);
            drv.StepFrame();
            drv.GetContext().OnMouseUp(guikit::MouseButton::Left);
            drv.StepFrame();
            drv.GetContext().AdvanceTime(0.12);
            drv.GetContext().OnMouseDown(guikit::MouseButton::Left);
            drv.StepFrame();
            drv.GetContext().OnMouseUp(guikit::MouseButton::Left);
            drv.StepFrame();
        };
        // 1st open: double-click in leftmost Name column (x ~ 40, outside the centered 82% modal card!)
        dblClickWorkspace(m_name_r.Center());
        CHECK(app.workspaceModal().isOpen());
        CHECK(app.workspaceModal().activeDocument() != nullptr);
        if (app.workspaceModal().activeDocument() != nullptr) {
            CHECK(app.workspaceModal().activeDocument()->root.target == "M");
        }
        // Close via Escape
        drv.GetContext().OnKeyDown(guikit::Key::Escape);
        drv.Settle(2u);
        CHECK(!app.workspaceModal().isOpen());

        // 2nd open: double-click AGAIN in leftmost Name column -> MUST NOT self-dismiss on opening click!
        dblClickWorkspace(m_name_r.Center());
        CHECK(app.workspaceModal().isOpen());
        // Close via backdrop click (top-left corner {8, 50}, outside the 82% modal card)
        drv.Click({8.0f, 50.0f});
        drv.Settle(2u);
        CHECK(!app.workspaceModal().isOpen());

        // 3rd open: double-click in Size column ("100x50") -> close via Escape
        dblClickWorkspace(m_size_r.Center());
        CHECK(app.workspaceModal().isOpen());
        drv.GetContext().OnKeyDown(guikit::Key::Escape);
        drv.Settle(2u);
        CHECK(!app.workspaceModal().isOpen());

        // 4th open: double-click in Value column (between Name and Size) at normal ~0.40s Windows cadence
        const guikit::Vec2 value_col_pt{(m_name_r.Right() + m_size_r.x) * 0.5f, m_name_r.Center().y};
        drv.GetContext().AdvanceTime(0.6);
        drv.GetContext().OnMouseMove(value_col_pt);
        drv.StepFrame();
        drv.GetContext().OnMouseDown(guikit::MouseButton::Left);
        drv.StepFrame();
        drv.GetContext().OnMouseUp(guikit::MouseButton::Left);
        drv.StepFrame();
        drv.GetContext().AdvanceTime(0.40);
        drv.GetContext().OnMouseDown(guikit::MouseButton::Left);
        drv.StepFrame();
        drv.GetContext().OnMouseUp(guikit::MouseButton::Left);
        drv.StepFrame();
        CHECK(app.workspaceModal().isOpen());
        app.workspaceModal().close();
        drv.Settle(1u);
    }

    // ── Test 2: MatrixGrid tile streaming, notation/precision, heatmap, plot stub & inline edit ──
    app.workspaceModal().openVariable("M");
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.workspaceModal().activeDocument();
        return doc && doc->has_data && drv.Exists("1.0000") && drv.Exists("101.0000");
    }));
    CHECK(drv.CountText("Workspace") >= 2u);
    CHECK(drv.ContainsText("NOTATION"));
    CHECK(drv.ContainsText("PRECISION"));
    CHECK(drv.ContainsText("(1,1) = 1"));
    CHECK(drv.ContainsText("100x50 double"));
    CHECK(drv.ContainsText("39.1 KB"));
    // Statistics bar is OFF by default; clicking left zone of Σ SplitButton toggles it ON/OFF
    // while preserving the selected metric bitmask.
    CHECK(!app.workspaceModal().view().statsSettings().visible);
    CHECK(!drv.Exists("min"));
    CHECK(drv.Click("\xCE\xA3"));
    drv.Settle(2u);
    CHECK(app.workspaceModal().view().statsSettings().visible);
    CHECK(drv.ContainsText("min"));
    CHECK(drv.ContainsText("max"));
    CHECK(drv.ContainsText("mean"));

    // Verify toggling OFF and back ON preserves custom selected metrics
    {
        const keel::u32 custom_mask =
            keel::to_underlying(StatBarFlag::Median) | keel::to_underlying(StatBarFlag::Std);
        app.workspaceModal().view().setStatsSettings({true, custom_mask});
        drv.Settle(2u);
        CHECK(drv.Exists("median") && drv.Exists("std") && !drv.Exists("min"));
        CHECK(drv.Click("\xCE\xA3")); // OFF
        drv.Settle(2u);
        CHECK(!app.workspaceModal().view().statsSettings().visible);
        CHECK(!drv.Exists("median"));
        CHECK(drv.Click("\xCE\xA3")); // ON again -> restores custom mask
        drv.Settle(2u);
        CHECK(app.workspaceModal().view().statsSettings().visible);
        CHECK(app.workspaceModal().view().statsSettings().mask == custom_mask);
        CHECK(drv.Exists("median") && drv.Exists("std"));
        app.workspaceModal().view().setStatsSettings({true, kDefaultStatBarMask});
        drv.Settle(2u);
    }
    // Verify clean layered Inspector modal chrome:
    // Row 1: TitleBar ("Inspector — M") -> Row 2: AddressBar ("Workspace > M")
    // -> Row 3: Matrix Tools Toolbar ("NOTATION" + "PRECISION") -> Row 4: Recessed Sunken Stats ("min" .. "n").
    {
        const guikit::Rect not_r = drv.GetBounds("NOTATION");
        const guikit::Rect prec_r = drv.GetBounds("PRECISION");
        const guikit::Rect fix_r = drv.GetBounds("fixed");
        const guikit::Rect auto_r = drv.GetBounds("auto");
        const guikit::Rect title_r = drv.GetBounds("Inspector \xE2\x80\x94 M");
        guikit::Rect ws_crumb_r{};
        const keel::usize ws_hits = drv.CountText("Workspace");
        for (keel::usize i = 0u; i < ws_hits; ++i) {
            const guikit::Rect cand = drv.GetBounds("Workspace", i);
            if (cand.y > title_r.Bottom() && cand.Bottom() < not_r.y) {
                ws_crumb_r = cand;
                break;
            }
        }
        CHECK(title_r.w > 1.0f && ws_crumb_r.w > 1.0f && not_r.w > 1.0f && prec_r.w > 1.0f);
        CHECK(fix_r.w > 1.0f && auto_r.w > 1.0f);
        CHECK(title_r.Bottom() < ws_crumb_r.y);
        CHECK(ws_crumb_r.Bottom() < not_r.y);
        CHECK(keel::abs(not_r.Center().y - prec_r.Center().y) < 8.0f);
        CHECK(prec_r.x > auto_r.Right());
        CHECK((auto_r.Right() - fix_r.x) < 220.0f);

        const guikit::Rect min_r = drv.GetBounds("min");
        const guikit::Rect n_r = drv.GetBounds("n");
        CHECK(min_r.w > 1.0f && n_r.w > 1.0f);
        CHECK(min_r.y > not_r.Bottom());
        CHECK((n_r.Right() - min_r.x) < 420.0f);
    }

    // Switch notation to exp & auto + change precision
    {
        InspectorDocument* doc = app.workspaceModal().activeDocument();
        CHECK(doc != nullptr);
        if (doc) {
            doc->matrix_view.setNotation(NotationMode::Exp);
            doc->matrix_view.setPrecision(2);
        }
    }
    drv.Settle(2u);
    CHECK(drv.Exists("1.00e+00"));
    {
        InspectorDocument* doc = app.workspaceModal().activeDocument();
        if (doc) {
            doc->matrix_view.setNotation(NotationMode::Auto);
            doc->matrix_view.setPrecision(4);
        }
    }
    drv.Settle(2u);
    CHECK(drv.Exists("1"));

    // Toggle Inline Plot stub split pane on and back off
    {
        InspectorDocument* doc = app.workspaceModal().activeDocument();
        if (doc) {
            doc->matrix_view.setShowPlot(true);
        }
    }
    drv.Settle(2u);
    CHECK(drv.ContainsText("INLINE PLOT"));
    CHECK(drv.ContainsText("Stub"));
    {
        InspectorDocument* doc = app.workspaceModal().activeDocument();
        if (doc) {
            doc->matrix_view.setShowPlot(false);
            doc->matrix_view.setNotation(NotationMode::Fixed);
            doc->matrix_view.setPrecision(4);
        }
    }
    drv.Settle(2u);
    CHECK(!drv.ContainsText("INLINE PLOT"));

    // Scroll MatrixGridView to bottom-right around row 92..100, col 47..50 -> M(100, 50) = 5000.0000
    {
        InspectorDocument* doc = app.workspaceModal().activeDocument();
        CHECK(doc != nullptr);
        if (doc) {
            doc->matrix_view.setScrollRow(92.0);
            doc->matrix_view.setScrollCol(47.0);
            doc->matrix_view.setHeatmap(true);
        }
    }
    CHECK(pumpUntil(drv, app, [&]() {
        return drv.Exists("5000.0000");
    }));

    // Scroll back to origin, test inline cell edit cancel via Escape (MUST NOT dismiss modal),
    // then mutate M(1,1) = 777
    {
        InspectorDocument* doc = app.workspaceModal().activeDocument();
        if (doc) {
            doc->matrix_view.setScrollRow(0.0);
            doc->matrix_view.setScrollCol(0.0);
            doc->matrix_view.setHeatmap(false);
        }
    }
    drv.Settle(2u);
    drv.PressKey(guikit::Key::F2);
    drv.Settle(2u);
    CHECK(app.workspaceModal().isOpen());
    if (const InspectorDocument* doc = app.workspaceModal().activeDocument()) {
        CHECK(doc->matrix_view.isEditingCell());
    }
    drv.PressKey(guikit::Key::Escape);
    drv.Settle(2u);
    CHECK(app.workspaceModal().isOpen());
    if (const InspectorDocument* doc = app.workspaceModal().activeDocument()) {
        CHECK(!doc->matrix_view.isEditingCell());
    }

    // Inline cell edit commit via F2 -> type -> Enter
    drv.PressKey(guikit::Key::F2);
    drv.Settle(2u);
    drv.TypeText("777");
    drv.PressKey(guikit::Key::Enter);
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.workspaceModal().activeDocument();
        return doc && !doc->matrix_view.isEditingCell() && drv.Exists("777.0000");
    }));

    // Real pointer double-click with frame gap between MouseDown and MouseUp (twice in a row!)
    // Verifies CanvasWidget does not steal focus on MouseUp and Popover resets `wasOpen` cleanly.
    {
        auto realDoubleClick = [&](guikit::Vec2 pt) {
            drv.GetContext().OnMouseMove(pt);
            drv.StepFrame();
            drv.GetContext().OnMouseDown(guikit::MouseButton::Left);
            drv.StepFrame();
            drv.GetContext().OnMouseUp(guikit::MouseButton::Left);
            drv.StepFrame();
            drv.GetContext().AdvanceTime(0.05);
            drv.GetContext().OnMouseDown(guikit::MouseButton::Left);
            drv.StepFrame();
            drv.GetContext().OnMouseUp(guikit::MouseButton::Left);
            drv.Settle(2u);
        };

        const guikit::Rect c101 = drv.GetBounds("101.0000");
        CHECK(c101.w > 1.0f);
        realDoubleClick(c101.Center());
        if (const InspectorDocument* doc = app.workspaceModal().activeDocument()) {
            CHECK(doc->matrix_view.isEditingCell());
        }
        // Bottom status bar must remain pinned at bottom of modal, NEVER pulled into the Popover scope!
        {
            const guikit::Rect sb_r = drv.GetBounds("read/write");
            CHECK(sb_r.w > 1.0f && sb_r.y > c101.Bottom() + 100.0f);
        }
        drv.TypeText("202");
        drv.PressKey(guikit::Key::Enter);
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && !doc->matrix_view.isEditingCell() && drv.Exists("202.0000");
        }));

        // Second consecutive double-click restores 101 via expression `100 + 1`
        const guikit::Rect c202 = drv.GetBounds("202.0000");
        CHECK(c202.w > 1.0f);
        realDoubleClick(c202.Center());
        if (const InspectorDocument* doc = app.workspaceModal().activeDocument()) {
            CHECK(doc->matrix_view.isEditingCell());
        }
        drv.TypeText("100 + 1");
        drv.PressKey(guikit::Key::Enter);
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && !doc->matrix_view.isEditingCell() && drv.Exists("101.0000");
        }));

        // Typed scalar & complex inline editing: `single` & `uint8` scalars keep class + saturate; `complex` edits cleanly
        keel::discard(app.session().eval("s_ed = single(5); u_ed = uint8(42); z_ed = [1+2i, complex(1, NaN)];"));
        CHECK(pumpUntil(drv, app, [&]() {
            if (app.session().isBusy()) return false;
            keel::u32 found = 0u;
            const auto ws = app.session().workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "s_ed" || ws[i].name == "u_ed" || ws[i].name == "z_ed") {
                    ++found;
                }
            }
            return found == 3u;
        }));

        // 1x1 uint8 scalar: double-click -> "300" -> saturates to 255 and remains class `uint8`!
        app.workspaceModal().openVariable("u_ed");
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->root.target == "u_ed" && doc->has_data && drv.ContainsText("(1,1) = 42");
        }));
        {
            const guikit::Rect min_r = drv.GetBounds("min");
            const guikit::Rect status_r = drv.GetBounds("(1,1) = 42");
            guikit::Rect cell42{};
            const keel::usize n42 = drv.CountText("42");
            for (keel::usize i = 0u; i < n42; ++i) {
                const guikit::Rect r = drv.GetBounds("42", i);
                if (r.x >= min_r.x && r.y > min_r.Bottom() + 10.0f && r.y < status_r.y) {
                    cell42 = r; // Modal renders after WorkspacePanel, so last match in grid y-range is the cell
                }
            }
            CHECK(cell42.w > 1.0f);
            realDoubleClick(cell42.Center());
        }
        if (const InspectorDocument* doc = app.workspaceModal().activeDocument()) {
            CHECK(doc->matrix_view.isEditingCell());
        }
        drv.TypeText("300");
        drv.PressKey(guikit::Key::Enter);
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && !doc->matrix_view.isEditingCell() &&
                   doc->inspect_data.self_meta.class_name == "uint8" &&
                   drv.Exists("255");
        }));

        // 1x1 single scalar: double-click -> "12.5" -> remains class `single`!
        app.workspaceModal().openVariable("s_ed");
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->root.target == "s_ed" && doc->has_data && drv.Exists("5.0000");
        }));
        realDoubleClick(drv.GetBounds("5.0000").Center());
        if (const InspectorDocument* doc = app.workspaceModal().activeDocument()) {
            CHECK(doc->matrix_view.isEditingCell());
        }
        drv.TypeText("12.5");
        drv.PressKey(guikit::Key::Enter);
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && !doc->matrix_view.isEditingCell() &&
                   doc->inspect_data.self_meta.class_name == "single" &&
                   drv.Exists("12.5000");
        }));

        // Complex matrix: double-click cell (1,1) -> "3-4i" -> updates cleanly
        app.workspaceModal().openVariable("z_ed");
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->root.target == "z_ed" && doc->has_data && drv.ContainsText("1.0000+2.0000i");
        }));
        realDoubleClick(drv.GetBounds("1.0000+2.0000i").Center());
        if (const InspectorDocument* doc = app.workspaceModal().activeDocument()) {
            CHECK(doc->matrix_view.isEditingCell());
        }
        drv.TypeText("3-4i");
        drv.PressKey(guikit::Key::Enter);
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && !doc->matrix_view.isEditingCell() && drv.ContainsText("3.0000-4.0000i");
        }));

        // Reopen `M` for Copy SplitButton & Export tests below
        app.workspaceModal().openVariable("M");
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->root.target == "M" && doc->has_data && drv.Exists("777.0000");
        }));
    }

    // ── Test 2b: Copy SplitButton (async IPC off-screen fetch, zero trailing commas, CSV/TSV/JSON & Precision) ─
    {
        drv.GetContext().SetClipboardText("");
        CHECK(drv.Exists("CSV"));
        const guikit::Rect csv_label_r = drv.GetBounds("CSV");
        CHECK(csv_label_r.w > 1.0f);

        // 1. Primary click copies entire 100x50 matrix `M` in Full lossless CSV via async IPC
        //    (columns > ~16 and rows > ~32 are NOT in TileCache -> must fetch cleanly with ZERO `,,` tails!).
        drv.Click(csv_label_r.Center());
        CHECK(pumpUntil(drv, app, [&]() {
            const keel::String clip = drv.GetContext().GetClipboardText();
            return !clip.empty() && clip.as_ref().ends_with(",5000");
        }));
        {
            const keel::String clip = drv.GetContext().GetClipboardText();
            const keel::StringRef s = clip.as_ref();
            CHECK(s.starts_with("777,101,201"));
            CHECK(s.find(",,") == keel::StringRef::npos);
            CHECK(s.ends_with(",4900,5000"));
            keel::usize nl_count = 0u;
            keel::usize first_line_commas = 0u;
            bool in_first_line = true;
            for (keel::usize i = 0u; i < s.size(); ++i) {
                if (s[i] == '\n') {
                    ++nl_count;
                    in_first_line = false;
                } else if (in_first_line && s[i] == ',') {
                    ++first_line_commas;
                }
            }
            CHECK(nl_count == 99u);
            CHECK(first_line_commas == 49u);
        }

        // 2. Open SplitButton dropdown chevron -> pick JSON + Match Display + Copy Now (JSON)
        //    (menu stays open on Format/Precision radio clicks via keepOpen, closes on Copy Now)
        const guikit::Vec2 chevron_pt{csv_label_r.Right() + 16.0f, csv_label_r.Center().y};
        drv.Click(chevron_pt);
        drv.Settle(2u);
        CHECK(drv.Exists("Full (Lossless)"));
        CHECK(drv.Exists("Match Display"));
        CHECK(drv.Exists("JSON"));
        CHECK(drv.Exists("Code"));

        CHECK(drv.Click("JSON"));
        drv.Settle(2u);
        CHECK(drv.Exists("Match Display")); // keepOpen kept dropdown open
        CHECK(drv.Click("Match Display"));
        drv.Settle(2u);
        CHECK(drv.Exists("Copy Now"));

        drv.GetContext().SetClipboardText("");
        CHECK(drv.Click("Copy Now"));
        CHECK(pumpUntil(drv, app, [&]() {
            const keel::String clip = drv.GetContext().GetClipboardText();
            return !clip.empty() && clip.as_ref().starts_with("[");
        }));
        {
            const keel::String clip = drv.GetContext().GetClipboardText();
            CHECK(clip.as_ref().find("777.0000") != keel::StringRef::npos);
            const auto parsed = keel::json::parse(clip.as_ref());
            CHECK(parsed.is_ok());
            if (parsed.is_ok()) {
                const keel::json::ValueView arr = parsed.value().root();
                CHECK(arr.is_array() && arr.size() == 100u);
                if (arr.size() == 100u) {
                    CHECK(arr[0u].is_array() && arr[0u].size() == 50u);
                    CHECK(keel::abs(arr[0u][0u].f64_or(0.0) - 777.0) < 1e-6);
                    CHECK(keel::abs(arr[0u][1u].f64_or(0.0) - 101.0) < 1e-6);
                    CHECK(keel::abs(arr[99u][49u].f64_or(0.0) - 5000.0) < 1e-6);
                }
            }
        }

        // 3. Copy settings persist across variable switches (`M` -> `P_copy`) & Custom precision (2 digits) + Full TSV work
        keel::discard(app.session().eval("P_copy = [pi, 1/3];"));
        CHECK(pumpUntil(drv, app, [&]() {
            if (app.session().isBusy()) return false;
            const auto ws = app.session().workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "P_copy") return true;
            }
            return false;
        }));
        app.workspaceModal().openVariable("P_copy");
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->root.target == "P_copy" && doc->has_data && drv.Exists("3.1416");
        }));
        CHECK(app.workspaceModal().view().copySettings().format == MatrixCopyFormat::Json);
        CHECK(app.workspaceModal().view().copySettings().precision_mode == MatrixCopyPrecisionMode::Display);

        // Custom 2-digit CSV on P_copy -> "3.14,0.33"
        app.workspaceModal().view().setCopySettings({MatrixCopyFormat::Csv, MatrixCopyPrecisionMode::Custom, 2});
        drv.Settle(2u);
        drv.GetContext().SetClipboardText("");
        CHECK(drv.Click("CSV"));
        CHECK(pumpUntil(drv, app, [&]() {
            return !drv.GetContext().GetClipboardText().empty();
        }));
        CHECK(drv.GetContext().GetClipboardText() == "3.14,0.33");

        // Full lossless TSV on P_copy -> "3.14159265358979\t0.333333333333333"
        app.workspaceModal().view().setCopySettings({MatrixCopyFormat::Tsv, MatrixCopyPrecisionMode::Full, 6});
        drv.Settle(2u);
        drv.GetContext().SetClipboardText("");
        CHECK(drv.Click("TSV"));
        CHECK(pumpUntil(drv, app, [&]() {
            return !drv.GetContext().GetClipboardText().empty();
        }));
        CHECK(drv.GetContext().GetClipboardText().as_ref().starts_with("3.14159265358979\t0.333333333333333"));

        // 4. Copy as Code (NumKit/MATLAB literal): 1x2 vector, 2x3 real matrix, and 2x2 complex matrix + engine eval round-trip!
        app.workspaceModal().view().setCopySettings({MatrixCopyFormat::Code, MatrixCopyPrecisionMode::Custom, 2});
        drv.Settle(2u);
        drv.GetContext().SetClipboardText("");
        CHECK(drv.Click("Code"));
        CHECK(pumpUntil(drv, app, [&]() {
            return !drv.GetContext().GetClipboardText().empty();
        }));
        CHECK(drv.GetContext().GetClipboardText() == "[3.14, 0.33]");

        keel::discard(app.session().eval(
            "C_code = [1, 2, 3; 4, 5, 6]; "
            "Z_code = [1+0i, -0.5+0.25i; 2-3i, complex(1, NaN)];"
        ));
        CHECK(pumpUntil(drv, app, [&]() {
            if (app.session().isBusy()) return false;
            bool has_c = false;
            bool has_z = false;
            const auto ws = app.session().workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "C_code") has_c = true;
                if (ws[i].name == "Z_code") has_z = true;
            }
            return has_c && has_z;
        }));

        app.workspaceModal().view().setCopySettings({MatrixCopyFormat::Code, MatrixCopyPrecisionMode::Full, 6});
        app.workspaceModal().openVariable("C_code");
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->root.target == "C_code" && doc->has_data && drv.Exists("6.0000");
        }));
        drv.GetContext().SetClipboardText("");
        CHECK(drv.Click("Code"));
        CHECK(pumpUntil(drv, app, [&]() {
            return !drv.GetContext().GetClipboardText().empty();
        }));
        CHECK(drv.GetContext().GetClipboardText() == "[1, 2, 3; ...\n 4, 5, 6]");

        // Ctrl+C on the focused grid follows the active copy format (`Code`) and dynamic `guikit::KeyAction::Copy` keymap
        {
            const guikit::Rect cell6_r = drv.GetBounds("6.0000");
            CHECK(cell6_r.w > 1.0f);
            drv.Click(cell6_r.Center());
            drv.Settle(2u);
            drv.GetContext().SetClipboardText("");
            drv.GetContext().OnKeyDown(guikit::Key::C, {.ctrl = true});
            drv.GetContext().OnKeyUp(guikit::Key::C, {});
            drv.Settle(2u);
            CHECK(drv.GetContext().GetClipboardText() == "[6]");

            // Remapping KeyAction::Copy in Context::GetKeymap() must automatically update both grid shortcut & SplitButton badge!
            guikit::Keymap saved_km = drv.GetContext().GetKeymap();
            guikit::Keymap custom_km = saved_km;
            custom_km.Bind(guikit::KeyAction::Copy, guikit::KeyChord(guikit::Key::C, false, false, true)); // Alt+C
            drv.GetContext().SetKeymap(custom_km);
            drv.Settle(2u);

            drv.GetContext().SetClipboardText("");
            drv.GetContext().OnKeyDown(guikit::Key::C, {.alt = true});
            drv.GetContext().OnKeyUp(guikit::Key::C, {});
            drv.Settle(2u);
            CHECK(drv.GetContext().GetClipboardText() == "[6]");

            const guikit::Rect code_btn_r = drv.GetBounds("Code");
            CHECK(code_btn_r.w > 1.0f);
            drv.Click({code_btn_r.Right() + 16.0f, code_btn_r.Center().y});
            drv.Settle(2u);
            CHECK(drv.Exists("Copy Now"));
            CHECK(drv.Exists("Alt+C"));
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);

            drv.GetContext().SetKeymap(saved_km);
            drv.Settle(1u);
        }

        // Negative zero (`-0.0`) normalization across Full CSV/Code
        {
            VarTileResponse neg_zero_tile{};
            neg_zero_tile.dtype = WireDType::Float64;
            neg_zero_tile.tile_rows = 1u;
            neg_zero_tile.tile_cols = 2u;
            const keel::f64 vals[2] = {-0.0, 1.5};
            neg_zero_tile.raw_bytes.resize(sizeof(vals));
            keel::mem_copy(neg_zero_tile.raw_bytes.data(), vals, sizeof(vals));
            CHECK(serializeTileForClipboard(
                neg_zero_tile, NotationMode::Fixed, 4,
                {MatrixCopyFormat::Csv, MatrixCopyPrecisionMode::Full, 6}
            ) == "0,1.5");
            CHECK(serializeTileForClipboard(
                neg_zero_tile, NotationMode::Fixed, 4,
                {MatrixCopyFormat::Code, MatrixCopyPrecisionMode::Full, 6}
            ) == "[0, 1.5]");
        }

        app.workspaceModal().openVariable("Z_code");
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->root.target == "Z_code" && doc->has_data && drv.ContainsText("1.0000+0.0000i");
        }));
        drv.GetContext().SetClipboardText("");
        CHECK(drv.Click("Code"));
        CHECK(pumpUntil(drv, app, [&]() {
            return !drv.GetContext().GetClipboardText().empty();
        }));
        {
            const keel::String z_clip = drv.GetContext().GetClipboardText();
            CHECK(z_clip == "[1+0i, -0.5+0.25i; ...\n 2-3i, complex(1, NaN)]");
            const keel::String rt_cmd = keel::format(
                "Z_rt = {}; Z_rt_ok = double(isequaln(Z_rt, Z_code));",
                z_clip
            );
            keel::discard(app.session().eval(rt_cmd.as_ref()));
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().isBusy()) return false;
                const auto ws = app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "Z_rt_ok" && ws[i].preview == "1") return true;
                }
                return false;
            }));
        }

        // Restore default copy settings and reopen `M` for export test below
        app.workspaceModal().view().setCopySettings({MatrixCopyFormat::Csv, MatrixCopyPrecisionMode::Full, 6});
        app.workspaceModal().openVariable("M");
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->root.target == "M" && doc->has_data && drv.Exists("777.0000");
        }));
    }

    // Export current slice to CSV and NumPy .npy files and verify contents
    {
        auto exp_dir_res = keel::fs_create_temp_dir("nk_exp_test_");
        CHECK(exp_dir_res.is_ok());
        if (exp_dir_res.is_ok()) {
            const keel::String exp_dir = keel::path_normalize(exp_dir_res.value());
            const keel::String csv_path = keel::path_join(exp_dir.as_ref(), "M.csv");
            const keel::String npy_path = keel::path_join(exp_dir.as_ref(), "M.npy");
            InspectorDocument* doc = app.workspaceModal().activeDocument();
            CHECK(doc != nullptr);
            if (doc) {
                CHECK(doc->matrix_view.requestExportToFile(
                    app.session(), InspectRoot::workspaceVar("M"), {}, doc->inspect_data.self_meta, MatrixExportFormat::Csv, csv_path.as_ref()));
                CHECK(doc->matrix_view.requestExportToFile(
                    app.session(), InspectRoot::workspaceVar("M"), {}, doc->inspect_data.self_meta, MatrixExportFormat::NumpyNpy, npy_path.as_ref()));
            }
            CHECK(pumpUntil(drv, app, [&]() {
                return keel::fs_exists(csv_path.as_ref()) && keel::fs_exists(npy_path.as_ref());
            }));
            auto csv_txt = keel::fs_read_text(csv_path.as_ref());
            CHECK(csv_txt.is_ok());
            if (csv_txt.is_ok()) {
                CHECK(csv_txt.value().as_ref().starts_with("777,101,201"));
            }
            auto npy_bytes = keel::fs_read_file(npy_path.as_ref());
            CHECK(npy_bytes.is_ok());
            if (npy_bytes.is_ok()) {
                const auto& b = npy_bytes.value();
                CHECK(b.size() >= 10u + 5000u * 8u);
                CHECK(b[0u] == 0x93u && b[1u] == 'N' && b[2u] == 'U' && b[3u] == 'M' && b[4u] == 'P' && b[5u] == 'Y');
            }
            keel::discard(keel::fs_remove_all(exp_dir.as_ref()));
        }
    }

    // ── Test 3: 3D Array Slice Pager & Per-Page Stats ───────────────────────
    app.workspaceModal().openVariable("V3");
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.workspaceModal().activeDocument();
        return doc && doc->has_data && doc->inspect_data.self_meta.dims.size() == 3u;
    }));
    {
        InspectorDocument* doc = app.workspaceModal().activeDocument();
        if (doc) {
            doc->matrix_view.setCurrentPage(1u); // Slice 2 -> 21..40
        }
    }
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.workspaceModal().activeDocument();
        return doc && doc->matrix_view.statsFetchedPage() == 1u &&
               drv.ContainsText("Slice:") &&
               drv.ContainsText("/3") &&
               drv.ContainsText("(1,1,2) = 21") &&
               drv.Exists("21.0000") && drv.Exists("40.0000");
    }));
    {
        const guikit::Rect slice_r = drv.GetBounds("Slice:");
        const guikit::Rect min_r = drv.GetBounds("min");
        const guikit::Rect not_r = drv.GetBounds("NOTATION");
        CHECK(slice_r.w > 1.0f && min_r.w > 1.0f && not_r.w > 1.0f);
        CHECK(slice_r.y > not_r.Bottom());
        CHECK(min_r.y > slice_r.Bottom());
        CHECK(drv.ContainsText("(:, :, 2)"));
    }

    // ── Test 3a: Arbitrary N-D SliceSpec Axes (`d1 x d3`, Transpose `↔`, Slice Stats & Edit) ─
    {
        // Protocol wire round-trip check for SliceSpec
        VarTileRequest treq_in;
        treq_in.root = InspectRoot::workspaceVar("V3");
        treq_in.row0 = 0u;
        treq_in.col0 = 0u;
        treq_in.rows = 4u;
        treq_in.cols = 3u;
        treq_in.slice.row_dim = 0u;
        treq_in.slice.col_dim = 2u;
        treq_in.slice.indices.push_back(0u);
        treq_in.slice.indices.push_back(1u);
        treq_in.slice.indices.push_back(0u);
        auto enc_t = encode_var_tile_req(77u, treq_in);
        CHECK(enc_t.is_ok());
        if (enc_t.is_ok()) {
            auto dec_t = decode_var_tile_req(enc_t.value().bytes());
            CHECK(dec_t.is_ok());
            if (dec_t.is_ok()) {
                CHECK(dec_t.value().slice == treq_in.slice);
            }
        }

        // Switch V3 (4x5x3) to slice `(:, 2, :)` (row_dim = 0, col_dim = 2, d2 = 1 -> 1-based 2):
        // Values: col 1 = [5,6,7,8], col 2 = [25,26,27,28], col 3 = [45,46,47,48], min=5, max=48, n=12.
        if (InspectorDocument* doc = app.workspaceModal().activeDocument()) {
            SliceSpec sp;
            sp.row_dim = 0u;
            sp.col_dim = 2u;
            sp.indices.push_back(0u);
            sp.indices.push_back(1u);
            sp.indices.push_back(0u);
            doc->matrix_view.setSliceSpec(keel::move(sp));
        }
        CHECK(pumpUntil(drv, app, [&]() {
            return drv.ContainsText("(:, 2, :)") &&
                   drv.Exists("4x3") &&
                   drv.Exists("5.0000") &&
                   drv.Exists("25.0000") &&
                   drv.Exists("48.0000") &&
                   drv.ContainsText("(1,2,1) = 5");
        }));

        // Verify multi-cell range selection on `(:, 2, :)` displays full N-D coordinates `(1,2,1)..(1,2,2)`
        const guikit::Rect cell5_r = drv.GetBounds("5.0000");
        CHECK(cell5_r.w > 1.0f);
        drv.Click(cell5_r.Center());
        drv.Settle(2u);
        drv.GetContext().OnKeyDown(guikit::Key::Right, {.shift = true});
        drv.StepFrame();
        drv.GetContext().OnKeyUp(guikit::Key::Right, {});
        drv.Settle(2u);
        CHECK(drv.ContainsText("(1,2,1)..(1,2,2)"));
        CHECK(drv.ContainsText("Sel 1x2"));

        // Click the procedural Swap icon button situated immediately left of the column axis select (`d3 (3)`)
        const guikit::Rect row_ax_r = drv.GetBounds("d1 (4)");
        const guikit::Rect col_ax_r = drv.GetBounds("d3 (3)");
        CHECK(row_ax_r.w > 1.0f && col_ax_r.w > 1.0f && col_ax_r.x > row_ax_r.Right());
        drv.Click({col_ax_r.x - 24.0f, col_ax_r.Center().y});
        CHECK(pumpUntil(drv, app, [&]() {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            return doc && doc->matrix_view.sliceSpec().row_dim == 2u &&
                   doc->matrix_view.sliceSpec().col_dim == 0u &&
                   drv.ContainsText("(:, 2, :)'") &&
                   drv.Exists("3x4") &&
                   drv.Exists("25.0000") &&
                   drv.Exists("48.0000");
        }));

        // Edit cell at grid (row=2, col=1) -> 0-based (r=1, c=0) on `(:, 2, :)'` => V3(1, 2, 2) = 25 -> 999
        const guikit::Rect cell25_r = drv.GetBounds("25.0000");
        CHECK(cell25_r.w > 1.0f);
        drv.Click(cell25_r.Center());
        CHECK(pumpUntil(drv, app, [&]() {
            return drv.ContainsText("(1,2,2) = 25");
        }));
        drv.PressKey(guikit::Key::Enter);
        drv.Settle(3u);
        {
            const InspectorDocument* doc = app.workspaceModal().activeDocument();
            CHECK(doc && doc->matrix_view.isEditingCell());
        }
        drv.TypeText("999");
        drv.PressKey(guikit::Key::Enter);
        CHECK(pumpUntil(drv, app, [&]() {
            return drv.Exists("999.0000") && drv.ContainsText("(1,2,2) = 999");
        }));

        // Verify V3(1,2,2) was updated cleanly in the engine without touching V3(2,2,1) (= 6)
        CHECK(drv.Exists("6.0000"));
        CHECK(drv.Exists("48.0000"));
    }

    // ── Test 3b: Multi-client standalone EngineSession::connect + InspectorView ─
    {
        bool ep_done = false;
        bool ep_ok = false;
        keel::String client_ep;
        keel::discard(app.session().requestClientEndpoint(
            [&](keel::u32, bool ok, keel::StringRef ep, keel::StringRef) {
                ep_done = true;
                ep_ok = ok;
                client_ep = keel::String::from(ep);
            }
        ));
        CHECK(pumpUntil(drv, app, [&]() { return ep_done; }));
        CHECK(ep_ok);
        CHECK(!client_ep.empty());

        if (ep_ok && !client_ep.empty()) {
            EngineSession aux_session;
            auto conn_res = aux_session.connect(client_ep.as_ref());
            CHECK(conn_res.is_ok());

            InspectorView aux_view;
            aux_view.openVariable("M");
            bool aux_minimized = false;
            bool aux_maximized = false;
            bool aux_closed = false;
            guikit::TestDriver aux_drv({1040.0f, 640.0f});
            {
                guikit::WindowHostService aux_host{};
                aux_host.getTitle = []() { return keel::String::from("NumKit — Inspector (M)"); };
                aux_host.isCustomTitleBar = []() { return true; };
                aux_host.supportsCustomTitleBar = []() { return true; };
                aux_host.isMaximized = [&aux_maximized]() { return aux_maximized; };
                aux_host.isFocused = []() { return true; };
                aux_host.isResizable = []() { return true; };
                aux_host.minimize = [&aux_minimized]() { aux_minimized = true; };
                aux_host.maximize = [&aux_maximized]() { aux_maximized = true; };
                aux_host.restore = [&aux_maximized]() { aux_maximized = false; };
                aux_host.requestClose = [&aux_closed]() { aux_closed = true; };
                aux_drv.GetContext().SetWindowHostService(keel::move(aux_host));
            }
            aux_drv.Mount([&](guikit::Context& ui) {
                aux_session.poll();
                aux_view.render(ui, aux_session, {
                    .show_title_bar = true,
                    .bind_to_window = true,
                    .show_var_switcher = true
                });
            }, 2u);

            const keel::u64 deadline = keel::monotonic_ms() + 5000ULL;
            bool aux_loaded = false;
            while (keel::monotonic_ms() < deadline) {
                aux_drv.StepFrame();
                if (aux_view.activeDocument() != nullptr &&
                    aux_view.activeDocument()->has_data &&
                    aux_drv.Exists("777.0000")) {
                    aux_loaded = true;
                    break;
                }
                keel::sleep_ms(2ULL);
            }
            CHECK(aux_loaded);

            // Standalone CSD window shares exact same TitleBar -> Unified Toolbar -> Sunken Stats layout as modal,
            // with dynamic "Inspector — M" header and working OS window controls.
            CHECK(aux_drv.Exists("Inspector \xE2\x80\x94 M"));
            CHECK(aux_drv.Exists("Workspace"));
            CHECK(!aux_drv.Exists("NumKit \xE2\x80\x94 Inspector (M)"));
            CHECK(!aux_drv.Exists("min"));
            CHECK(aux_drv.Click("\xCE\xA3"));
            aux_drv.Settle(2u);
            {
                const guikit::Rect aux_title_r = aux_drv.GetBounds("Inspector \xE2\x80\x94 M");
                const guikit::Rect aux_ws_r = aux_drv.GetBounds("Workspace", 0u);
                const guikit::Rect aux_not_r = aux_drv.GetBounds("NOTATION");
                const guikit::Rect aux_prec_r = aux_drv.GetBounds("PRECISION");
                const guikit::Rect aux_min_r = aux_drv.GetBounds("min");
                CHECK(aux_title_r.w > 1.0f && aux_title_r.y < 34.0f);
                CHECK(aux_ws_r.w > 1.0f && aux_not_r.w > 1.0f && aux_prec_r.w > 1.0f);
                CHECK(aux_title_r.Bottom() < aux_ws_r.y);
                CHECK(aux_ws_r.Bottom() < aux_not_r.y);
                CHECK(keel::abs(aux_not_r.Center().y - aux_prec_r.Center().y) < 8.0f);
                CHECK(aux_min_r.w > 1.0f && aux_min_r.y > aux_not_r.Bottom());
                CHECK(aux_drv.GetContext().ResolveWindowHitRegion({520.0f, 17.0f}) == guikit::WindowHitRegion::Caption);
                aux_drv.DoubleClick({520.0f, 17.0f});
                CHECK(aux_maximized);
                aux_drv.DoubleClick({520.0f, 17.0f});
                CHECK(!aux_maximized);
                aux_drv.Click({1040.0f - 111.0f, 17.0f});
                CHECK(aux_minimized);
                aux_drv.Click({1040.0f - 67.0f, 17.0f});
                CHECK(aux_maximized);
                aux_drv.Click({1040.0f - 23.0f, 17.0f});
                CHECK(aux_closed);
            }

            // Mutate M(1,1) = 888 from the external inspector -> main IDE automatically sees 888.0000
            const keel::u64 ide_gen_before = app.session().workspaceGeneration();
            MutateVarRequest aux_mut;
            aux_mut.kind = MutateKind::SetCellExpr;
            aux_mut.root = InspectRoot::workspaceVar("M");
            aux_mut.row = 0u;
            aux_mut.col = 0u;
            aux_mut.new_name = keel::String::from("888");
            bool aux_mut_done = false;
            keel::discard(aux_session.mutateVar(aux_mut, [&](keel::u32, MutateVarResponse mr) {
                aux_mut_done = mr.ok;
            }));
            CHECK(pumpUntil(drv, app, [&]() {
                aux_drv.StepFrame();
                return aux_mut_done && app.session().workspaceGeneration() > ide_gen_before;
            }));

            // Disconnecting auxiliary inspector MUST NOT disconnect the primary IDE engine
            aux_session.stop();
            CHECK(app.session().isConnected());
        }
    }

    // ── Test 4: Struct Drill-In + Breadcrumb + StructAddField Mutation ──────
    app.workspaceModal().openVariable("s");
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.workspaceModal().activeDocument();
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
    app.workspaceModal().openVariable("s", keel::ArrayRef<InspectStep>(drill_path, 3u));
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.workspaceModal().activeDocument();
        return doc && doc->has_data && doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar &&
               drv.Exists("101.0000") && drv.Exists("109.0000");
    }));

    // Navigate back to root 's' via Breadcrumb click on "s" (aligned horizontally with ".arr")
    const guikit::Rect arr_crumb_rect = drv.GetBounds(".arr");
    CHECK(arr_crumb_rect.w > 1.0f);
    const keel::usize s_count = drv.CountText("s");
    CHECK(s_count >= 1u);
    bool clicked_s_crumb = false;
    for (keel::usize si = 0u; si < s_count; ++si) {
        const guikit::Rect sr = drv.GetBounds("s", si);
        if (keel::abs(sr.Center().y - arr_crumb_rect.Center().y) < 12.0f && sr.x < arr_crumb_rect.x) {
            drv.Click(sr.Center());
            clicked_s_crumb = true;
            break;
        }
    }
    CHECK(clicked_s_crumb);
    CHECK(pumpUntil(drv, app, [&]() {
        const InspectorDocument* doc = app.workspaceModal().activeDocument();
        return doc && doc->has_data && doc->path.empty() &&
               doc->inspect_data.node_kind == InspectNodeKind::StructScalar;
    }));

    MutateVarRequest add_field;
    add_field.kind = MutateKind::StructAddField;
    add_field.root = InspectRoot::workspaceVar("s");
    add_field.new_name = keel::String::from("extra");
    bool add_done = false;
    bool add_ok = false;
    keel::discard(app.session().mutateVar(add_field, [&](keel::u32, MutateVarResponse mr) {
        add_done = true;
        add_ok = mr.ok;
    }));
    CHECK(pumpUntil(drv, app, [&]() {
        return add_done && drv.ContainsText("extra");
    }));
    CHECK(add_ok);

    // Verify Variable Inspector runs as an ~82% modal (never merged into Current Folder or DockLayout),
    // supports fullscreen toggle, and dismisses cleanly on Escape
    CHECK(app.workspaceModal().isOpen());
    {
        const keel::u32 files_node = app.dockLayout().FindPanelNode("filesystem");
        CHECK(files_node != guikit::kDockInvalidNode);
        CHECK(app.dockLayout().Nodes()[files_node].panelIds.size() == 1u);
    }
    // Double-clicking the embedded modal title bar toggles fullscreen on and back off
    CHECK(!app.workspaceModal().isFullscreen());
    {
        const guikit::Rect hdr_r = drv.GetBounds("Inspector \xE2\x80\x94 s");
        CHECK(hdr_r.w > 1.0f);
        drv.DoubleClick(hdr_r.Center());
        drv.Settle(2u);
        CHECK(app.workspaceModal().isFullscreen());

        const guikit::Rect hdr_fs_r = drv.GetBounds("Inspector \xE2\x80\x94 s");
        CHECK(hdr_fs_r.w > 1.0f && hdr_fs_r.y < 34.0f);
        drv.DoubleClick(hdr_fs_r.Center());
        drv.Settle(2u);
        CHECK(!app.workspaceModal().isFullscreen());
    }
    app.workspaceModal().setFullscreen(true);
    drv.Settle(1u);
    CHECK(app.workspaceModal().isFullscreen());
    app.workspaceModal().setFullscreen(false);
    drv.Settle(1u);
    drv.GetContext().OnKeyDown(guikit::Key::Escape);
    drv.Settle(2u);
    CHECK(!app.workspaceModal().isOpen());

    // ── Test 5: Live Cancel of Infinite Loop & Clean Recovery ───────────────
    keel::discard(app.session().eval("while true; end"));
    CHECK(app.session().isBusy());
    keel::sleep_ms(20ULL);
    app.session().cancelEval();
    CHECK(pumpUntil(drv, app, [&]() {
        return !app.session().isBusy();
    }));

    keel::discard(app.session().eval("ok_after = 99;"));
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
        keel::discard(app.session().eval(keel::format("cd('{}');", escaped_dir), true));
        CHECK(pumpUntil(drv, app, [&]() {
            return keel::path_normalize(app.session().cwd()) == tmp_dir &&
                   drv.Exists("run_demo.m") && drv.Exists("helper_scale.m");
        }));

        // Debounced live syntax check on unsaved editor tab (diagnostic count shown in CodeEditor status bar, no top banner)
        app.editorPanel().newUntitled("x = [1 2;");
        CHECK(pumpUntil(drv, app, [&]() {
            const ScriptDocument* doc = app.editorPanel().activeDocument();
            return doc && doc->syntax_checked_revision == doc->last_edit_revision &&
                   !doc->diagnostics.empty();
        }));
        CHECK(!drv.ContainsText("error(s)"));
        app.editorPanel().closeDocument(keel::as<keel::usize>(app.editorPanel().activeIndex()));

        // Open script, set breakpoint on line 2, run under debugger
        CHECK(app.editorPanel().openFile(run_path.as_ref()));
        if (ScriptDocument* doc = app.editorPanel().activeDocument()) {
            doc->breakpoints.push_back(2u);
        }
        app.editorPanel().runActiveScript(app.session(), false);
        CHECK(pumpUntil(drv, app, [&]() {
            return app.session().isDebugPaused() &&
                   app.session().debugState().line == 2u &&
                   drv.ContainsText("Engine: Paused");
        }));
        CHECK(!drv.Exists("Call Stack"));
        CHECK(!drv.Exists("Watches"));

        // StepInto -> inside helper_scale (Auto-Open Paused File opens & focuses helper_scale.m)
        app.session().debugStep({.action = WireDebugAction::StepInto});
        CHECK(pumpUntil(drv, app, [&]() {
            const ScriptDocument* active = app.editorPanel().activeDocument();
            return app.session().isDebugPaused() &&
                   app.session().debugState().frames.size() >= 2u &&
                   active != nullptr && active->title == "helper_scale.m";
        }));

        // StepOver -> executes `t = x * 2;`, pauses on line 3 (`y = t + 1;`)
        app.session().debugStep({.action = WireDebugAction::StepOver});
        CHECK(pumpUntil(drv, app, [&]() {
            return app.session().isDebugPaused() &&
                   app.session().debugState().line == 3u &&
                   drv.ContainsText("20");
        }));

        // Select caller frame (index 1) -> auto-focuses run_demo.m & sees A = 10
        keel::discard(app.session().debugSelectFrame(1u));
        CHECK(pumpUntil(drv, app, [&]() {
            const ScriptDocument* active = app.editorPanel().activeDocument();
            return app.session().isDebugPaused() &&
                   app.session().debugState().selected_depth == 1u &&
                   active != nullptr && active->title == "run_demo.m" &&
                   drv.Exists("A");
        }));

        // Continue -> completes script, B = 21 appears in base workspace
        app.session().debugStep({.action = WireDebugAction::Continue});
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isDebugPaused() && !app.session().isBusy() &&
                   drv.Exists("B") &&
                   drv.ContainsText("Engine: Idle") &&
                   drv.ContainsText("CPU:") &&
                   drv.ContainsText("RAM:");
        }));

        // Command Window: unified MATLAB-style surface (single output+input area, no split input/Run button),
        // icon-only top toolbar keeps Stop button permanently mounted without text labels
        CHECK(!drv.Exists("K>>"));
        CHECK(!drv.Exists("Run"));
        CHECK(!drv.Exists("Stop on Error"));
        CHECK(app.toolbar().runControls().stopButtonId().IsValid());
        const guikit::Id console_id = app.terminalPanel().terminalId();
        CHECK(console_id.IsValid());
        const guikit::Rect console_rect = drv.GetBounds(console_id);
        CHECK(console_rect.w > 40.0f && console_rect.h > 40.0f);

        drv.Click(console_rect.Center());
        CHECK(drv.GetContext().IsFocused(console_id));
        drv.TypeText("cmd_one = 11;");
        drv.PressKey(guikit::Key::Enter);
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() && drv.ContainsText("cmd_one");
        }));
        CHECK(drv.GetContext().IsFocused(console_id));

        // Second command typed immediately without re-clicking console
        drv.TypeText("cmd_two = 22;");
        drv.PressKey(guikit::Key::Enter);
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() && drv.ContainsText("cmd_two");
        }));
        CHECK(drv.GetContext().IsFocused(console_id));

        // History recall via Up arrow & clear via Escape
        drv.PressKey(guikit::Key::Up);
        CHECK(app.session().consoleBuffer().Input() == "cmd_two = 22;");
        drv.PressKey(guikit::Key::Escape);
        CHECK(app.session().consoleBuffer().Input().empty());

        // Multi-line console output auto-scrolls unified console to the bottom
        keel::discard(app.session().eval("for k_scr = 1:40, disp(k_scr); end"));
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() &&
                   app.terminalPanel().terminalScrollY() > 0.0f;
        }));

        // Command Window Zoom (`Ctrl + Wheel`, `Ctrl + =/-`, 2D horizontal auto-scroll, floating `%` reset badge)
        CHECK(keel::abs(app.terminalPanel().terminalZoom() - 1.0f) < 1e-4f);
        CHECK(app.terminalPanel().zoomBadgeRect().w <= 0.0f);
        {
            const keel::f32 scroll_before_zoom = app.terminalPanel().terminalScrollY();
            drv.GetContext().OnMouseMove(console_rect.Center());
            drv.StepFrame();
            drv.GetContext().SetKeyModifiers({.ctrl = true});
            drv.GetContext().OnMouseWheel(0.0f, 1.0f);
            drv.StepFrame();
            drv.GetContext().OnMouseWheel(0.0f, 1.0f);
            drv.StepFrame();
            drv.GetContext().SetKeyModifiers({});
            drv.Settle(2u);
            CHECK(keel::abs(app.terminalPanel().terminalZoom() - 1.20f) < 1e-3f);
            CHECK(app.terminalPanel().terminalScrollY() > scroll_before_zoom);
            CHECK(drv.Exists("120%"));
            CHECK(app.terminalPanel().zoomBadgeRect().w > 10.0f);

            // Keyboard `Ctrl + =` zooms to 130%, `Ctrl + -` zooms back to 120%
            drv.GetContext().OnKeyDown(guikit::Key::Equal, {.ctrl = true});
            drv.GetContext().OnKeyUp(guikit::Key::Equal, {});
            drv.Settle(2u);
            CHECK(keel::abs(app.terminalPanel().terminalZoom() - 1.30f) < 1e-3f);
            CHECK(drv.Exists("130%"));

            drv.GetContext().OnKeyDown(guikit::Key::Minus, {.ctrl = true});
            drv.GetContext().OnKeyUp(guikit::Key::Minus, {});
            drv.Settle(2u);
            CHECK(keel::abs(app.terminalPanel().terminalZoom() - 1.20f) < 1e-3f);

            // At 250% zoom, typing a long prompt expression auto-scrolls horizontally (`scrollX > 0`)
            app.terminalPanel().setTerminalZoom(2.50f);
            drv.Settle(2u);
            CHECK(drv.Exists("250%"));
            drv.TypeText("long_zoomed_expression = 1 + 2 + 3 + 4 + 5 + 6 + 7 + 8 + 9 + 10 + 11 + 12 + 13 + 14;");
            drv.Settle(2u);
            CHECK(app.terminalPanel().terminalScrollX() > 0.0f);
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(keel::abs(app.terminalPanel().terminalScrollX()) < 1e-3f);

            // Clicking the floating `250%` badge resets Command Window zoom cleanly back to 100%
            const guikit::Rect badge_r = app.terminalPanel().zoomBadgeRect();
            CHECK(badge_r.w > 10.0f);
            drv.Click(badge_r.Center());
            drv.Settle(2u);
            CHECK(keel::abs(app.terminalPanel().terminalZoom() - 1.0f) < 1e-4f);
            CHECK(app.terminalPanel().zoomBadgeRect().w <= 0.0f);
            CHECK(!drv.Exists("250%"));
        }

        // Error output in Light themes (`Pulse Light`): `Error: ...` renders with high-contrast visible ink (>= 4.5:1)
        app.setThemePreset(guikit::ThemePreset::PulseLight);
        drv.Settle(2u);
        keel::discard(app.session().eval("notfunc_undefined_sym"));
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() && drv.ContainsText("Error:");
        }));
        {
            const guikit::Color console_bg = drv.GetContext().GetTheme().syntax.editorBg.WithAlpha(255u);
            bool found_err = false;
            for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                if (ft.Text().starts_with("Error:") && ft.Text().find("notfunc_undefined_sym") != keel::StringRef::npos) {
                    found_err = true;
                    CHECK(guikit::Color::ContrastRatio(ft.color.WithAlpha(255u), console_bg) >= 4.5f);
                }
            }
            CHECK(found_err);
        }
        app.setThemePreset(guikit::ThemePreset::Dark);
        drv.Settle(2u);

        app.session().stop();
        keel::discard(keel::fs_remove_all(tmp_dir.as_ref()));
    } else {
        app.session().stop();
    }

    CHECK(!app.session().isConnected());

    // ── Test 7: CSD HeaderBar, stretched CWD bar, native & virtual-FS folder dialogs ─
    {
        bool csd_enabled = true;
        bool native_dialogs = true;
        bool maximized = false;
        bool minimized = false;
        bool close_requested = false;
        bool move_started = false;
        bool native_select_folder_called = false;
        guikit::WindowHostService mock_host{};
        mock_host.getTitle = []() { return keel::String::from("NumKit IDE"); };
        mock_host.isCustomTitleBar = [&csd_enabled]() { return csd_enabled; };
        mock_host.supportsCustomTitleBar = []() { return true; };
        mock_host.isMaximized = [&maximized]() { return maximized; };
        mock_host.isFocused = []() { return true; };
        mock_host.isResizable = []() { return true; };
        mock_host.minimize = [&minimized]() { minimized = true; };
        mock_host.maximize = [&maximized]() { maximized = true; };
        mock_host.restore = [&maximized]() { maximized = false; };
        mock_host.requestClose = [&close_requested]() { close_requested = true; };
        mock_host.startSystemMove = [&move_started]() { move_started = true; };
        mock_host.supportsFileDialogs = [&native_dialogs]() { return native_dialogs; };
        mock_host.showFileDialog = [&native_select_folder_called](const guikit::FileDialogOptions& opts) {
            if (opts.kind == guikit::FileDialogKind::SelectFolder) {
                native_select_folder_called = true;
            }
            return guikit::FileDialogResult{.accepted = false, .supported = true, .paths = {}};
        };

        drv.GetContext().SetWindowHostService(keel::move(mock_host));
        drv.Settle(2u);

        CHECK(drv.Exists("File"));
        CHECK(drv.Exists("Engine"));
        CHECK(drv.Exists("View"));
        CHECK(drv.Exists("Layout"));
        CHECK(app.toolbar().workingDirBar().browseButtonId().IsValid());
        CHECK(!drv.Exists("Editor"));             // Flat document tabs: no nested 'Editor' wrapper tab
        CHECK(!drv.Exists("Variable Inspector")); // Flat inspector tabs: no nested wrapper tab

        // Brand left + active filename centered in 34 dp HeaderBar;
        // compact menus + 2 icon-only action groups ([New Save SaveAs] | [Run RunSection Stop]) + CWD bar share Row 2 Toolbar
        const RunControlsBar& rc = app.toolbar().runControls();
        CHECK(rc.newButtonId().IsValid());
        CHECK(rc.saveButtonId().IsValid());
        CHECK(rc.saveAsButtonId().IsValid());
        CHECK(rc.runButtonId().IsValid());
        CHECK(rc.runSectionButtonId().IsValid());
        CHECK(rc.stopButtonId().IsValid());

        CHECK(!drv.Exists("NumKit IDE"));
        guikit::Rect logo_rect{};
        guikit::Color logo_tint{0u, 0u, 0u, 0u};
        for (const guikit::FoundImageMask& fm : drv.RenderedImageMasks()) {
            if (fm.source == numkit::ide::appWordmarkMaskAssetPath()) {
                logo_rect = fm.bounds;
                logo_tint = fm.tint;
                break;
            }
        }
        const guikit::Rect file_rect = drv.GetBounds("File");
        const guikit::Rect view_rect = drv.GetBounds("View");
        const guikit::Rect layout_rect = drv.GetBounds("Layout");
        const guikit::Rect new_rect = drv.GetBounds(rc.newButtonId());
        const guikit::Rect save_rect = drv.GetBounds(rc.saveButtonId());
        const guikit::Rect save_as_rect = drv.GetBounds(rc.saveAsButtonId());
        const guikit::Rect run_rect = drv.GetBounds(rc.runButtonId());
        const guikit::Rect run_sec_rect = drv.GetBounds(rc.runSectionButtonId());
        const guikit::Rect stop_rect = drv.GetBounds(rc.stopButtonId());
        const WorkingDirBar& wdb = app.toolbar().workingDirBar();
        CHECK(wdb.backButtonId().IsValid());
        CHECK(wdb.forwardButtonId().IsValid());
        CHECK(wdb.upButtonId().IsValid());
        CHECK(wdb.browseButtonId().IsValid());
        const guikit::Rect back_rect = drv.GetBounds(wdb.backButtonId());
        const guikit::Rect fwd_rect = drv.GetBounds(wdb.forwardButtonId());
        const guikit::Rect up_rect = drv.GetBounds(wdb.upButtonId());
        const guikit::Rect browse_rect = drv.GetBounds(wdb.browseButtonId());
        CHECK(logo_rect.w > 45.0f && logo_rect.h >= 11.0f && logo_rect.x < 32.0f && logo_rect.y < 34.0f);
        CHECK(keel::abs((logo_rect.w / logo_rect.h) - numkit::ide::kAppWordmarkAspect) < 0.4f);
        CHECK(logo_tint.a == 255u && logo_tint.r >= 200u && logo_tint.g >= 200u && logo_tint.b >= 200u);
        CHECK(drv.GetContext().ResolveWindowHitRegion(logo_rect.Center()) == guikit::WindowHitRegion::Caption);
        CHECK(file_rect.w > 1.0f && file_rect.y >= 34.0f && file_rect.y < 74.0f);
        CHECK(view_rect.Right() < 260.0f); // Compact MenuBar must fit tightly, never consume half the toolbar
        CHECK(layout_rect.x > view_rect.Right() && layout_rect.Right() < 320.0f);
        CHECK(new_rect.w > 1.0f && new_rect.y >= 34.0f && new_rect.y < 74.0f);
        CHECK(save_rect.w > 1.0f && save_rect.y >= 34.0f && save_rect.y < 74.0f);
        CHECK(save_as_rect.w > 1.0f && save_as_rect.y >= 34.0f && save_as_rect.y < 74.0f);
        CHECK(run_rect.w > 1.0f && run_rect.y >= 34.0f && run_rect.y < 74.0f);
        CHECK(run_sec_rect.w > 1.0f && run_sec_rect.y >= 34.0f && run_sec_rect.y < 74.0f);
        CHECK(stop_rect.w > 1.0f && stop_rect.y >= 34.0f && stop_rect.y < 74.0f);
        CHECK(back_rect.w > 1.0f && fwd_rect.w > 1.0f && up_rect.w > 1.0f && browse_rect.w > 1.0f);
        CHECK(keel::abs(back_rect.w - back_rect.h) < 2.0f);
        CHECK(keel::abs(fwd_rect.w - fwd_rect.h) < 2.0f);
        CHECK(keel::abs(up_rect.w - up_rect.h) < 2.0f);
        CHECK(keel::abs(browse_rect.w - browse_rect.h) < 2.0f);
        CHECK(keel::abs(back_rect.Center().y - new_rect.Center().y) < 1.5f);
        CHECK(keel::abs(browse_rect.Center().y - new_rect.Center().y) < 1.5f);
        CHECK(keel::abs((fwd_rect.x - back_rect.Right()) - (save_rect.x - new_rect.Right())) < 1.0f);
        CHECK(new_rect.x > layout_rect.Right());
        CHECK(save_rect.x > new_rect.Right());
        CHECK(save_as_rect.x > save_rect.Right());
        CHECK(run_rect.x > save_as_rect.Right());
        CHECK(run_sec_rect.x > run_rect.Right());
        CHECK(stop_rect.x > run_sec_rect.Right());
        CHECK(back_rect.x > stop_rect.Right());
        CHECK(fwd_rect.x > back_rect.Right());
        CHECK(up_rect.x > fwd_rect.Right());
        CHECK(browse_rect.x > up_rect.Right());
        CHECK(browse_rect.x > stop_rect.Right());
        CHECK(drv.GetContext().ResolveWindowHitRegion(file_rect.Center()) == guikit::WindowHitRegion::Client);
        CHECK(drv.GetContext().ResolveWindowHitRegion(run_rect.Center()) == guikit::WindowHitRegion::Client);
        CHECK(drv.GetContext().ResolveWindowHitRegion(stop_rect.Center()) == guikit::WindowHitRegion::Client);
        CHECK(drv.GetContext().ResolveWindowHitRegion(browse_rect.Center()) == guikit::WindowHitRegion::Client);

        // Verify File -> Save Script As... and Engine -> Stop on Error / Auto-Open Paused File menu entries
        CHECK(drv.Click("File"));
        CHECK(drv.Exists("Save Script As..."));
        drv.PressKey(guikit::Key::Escape);
        drv.Settle(2u);

        CHECK(drv.Click("Engine"));
        CHECK(drv.Exists("Stop on Error"));
        CHECK(drv.Exists("Auto-Open Paused File"));
        CHECK(!app.editorPanel().stopOnError());
        CHECK(drv.Click("Stop on Error"));
        CHECK(app.editorPanel().stopOnError());
        CHECK(drv.Click("Stop on Error"));
        CHECK(!app.editorPanel().stopOnError());
        drv.PressKey(guikit::Key::Escape);
        drv.Settle(2u);

        // Layout menu: panel visibility checkboxes, sidebars, Open…, surface modes, Reset Layout
        CHECK(drv.Click("Layout"));
        CHECK(drv.Exists("Figures"));
        CHECK(drv.Exists("Workspace Mode"));
        CHECK(drv.Exists("Figures Mode"));
        CHECK(drv.Exists("Reset Layout"));
        CHECK(!drv.Exists("Theme"));
        CHECK(!drv.Exists("Editor Theme"));
        CHECK(!drv.Exists("UI Scale"));

        // Inspect Mode nested submenu (Modal Dialog / Separate Window)
        CHECK(drv.MoveTo("Workspace Mode"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Exists("Modal Dialog"));
        CHECK(drv.Exists("Separate Window"));
        CHECK(!drv.Exists("Docked Tab"));
        CHECK(app.workspaceMode() == IdeSurfaceMode::ModalDialog);
        CHECK(drv.Click("Separate Window"));
        CHECK(app.workspaceMode() == IdeSurfaceMode::SeparateWindow);
        CHECK(app.workspaceInSeparateWindow());
        CHECK(drv.Click("Modal Dialog"));
        CHECK(app.workspaceMode() == IdeSurfaceMode::ModalDialog);
        CHECK(!app.workspaceInSeparateWindow());

        // Figure Mode nested submenu (Don't Open Window / Open Window + Modal Dialog / Separate Window)
        CHECK(drv.MoveTo("Figures Mode"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Exists("Don't Open Window"));
        CHECK(drv.Exists("Open Window"));
        CHECK(drv.Exists("Modal Dialog"));
        CHECK(drv.Exists("Separate Window"));
        CHECK(!drv.Exists("Docked Tab"));
        CHECK(!app.autoOpenFigures());
        CHECK(app.figuresMode() == IdeSurfaceMode::ModalDialog);
        CHECK(drv.Click("Open Window"));
        CHECK(app.autoOpenFigures());
        CHECK(drv.Click("Don't Open Window"));
        CHECK(!app.autoOpenFigures());
        CHECK(drv.Click("Separate Window"));
        CHECK(app.figuresMode() == IdeSurfaceMode::SeparateWindow);
        CHECK(drv.Click("Modal Dialog"));
        CHECK(app.figuresMode() == IdeSurfaceMode::ModalDialog);

        // Terminal Mode nested submenu (Modal Dialog / Separate Window)
        CHECK(drv.Exists("Open Terminal"));
        CHECK(drv.MoveTo("Terminal Mode"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Exists("Modal Dialog"));
        CHECK(drv.Exists("Separate Window"));
        CHECK(app.terminalMode() == IdeSurfaceMode::ModalDialog);
        CHECK(drv.Click("Separate Window"));
        CHECK(app.terminalMode() == IdeSurfaceMode::SeparateWindow);
        CHECK(app.terminalInSeparateWindow());
        CHECK(drv.Click("Modal Dialog"));
        CHECK(app.terminalMode() == IdeSurfaceMode::ModalDialog);
        CHECK(!app.terminalInSeparateWindow());

        drv.PressKey(guikit::Key::Escape);
        drv.Settle(2u);

        // View menu: Theme, Editor Theme, UI Scale
        CHECK(drv.Click("View"));
        CHECK(!drv.Exists("Inspect in Separate Window"));
        CHECK(!drv.Exists("Figures in Separate Window"));
        CHECK(!drv.Exists("Dark Theme"));
        CHECK(!drv.Exists("Custom Title Bar"));
        CHECK(!drv.Exists("Workspace Mode"));
        CHECK(!drv.Exists("Figures Mode"));
        CHECK(!drv.Exists("Reset Layout"));
        CHECK(drv.Exists("Theme"));
        CHECK(drv.Exists("Editor Theme"));
        CHECK(drv.Exists("UI Scale"));

        // UI Scale nested submenu (Zoom In / Out / Reset + 75%..200%)
        CHECK(keel::abs(app.uiScale() - 1.0f) < 0.001f);
        CHECK(drv.MoveTo("UI Scale"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Exists("Zoom In"));
        CHECK(drv.Exists("Zoom Out"));
        CHECK(drv.Exists("Reset Zoom"));
        CHECK(drv.Exists("75%"));
        CHECK(drv.Exists("100%"));
        CHECK(drv.Exists("125%"));
        CHECK(drv.Exists("200%"));
        CHECK(drv.Click("125%"));
        drv.Settle(2u);
        CHECK(keel::abs(app.uiScale() - 1.25f) < 0.001f);
        CHECK(drv.Click("Zoom In"));
        drv.Settle(2u);
        CHECK(keel::abs(app.uiScale() - 1.50f) < 0.001f);
        CHECK(drv.Click("Zoom Out"));
        drv.Settle(2u);
        CHECK(keel::abs(app.uiScale() - 1.25f) < 0.001f);
        CHECK(drv.Click("Reset Zoom"));
        drv.Settle(2u);
        CHECK(keel::abs(app.uiScale() - 1.0f) < 0.001f);

        // Theme nested submenu (all 14 GuiKit presets)
        CHECK(drv.MoveTo("Theme"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Exists("Nord"));
        CHECK(drv.Exists("Dracula"));
        CHECK(drv.Exists("Catppuccin Mocha"));
        CHECK(drv.Exists("Classic 98"));
        CHECK(drv.Exists("Commander"));
        CHECK(drv.Exists("Pulse Dark"));
        CHECK(drv.Click("Dracula"));
        drv.Settle(2u);
        CHECK(app.themePreset() == guikit::ThemePreset::Dracula);
        CHECK(drv.GetContext().GetTheme().preset == guikit::ThemePreset::Dracula);

        // Classic 98 theme: navy TitleBar tints monochrome wordmark pure white, silver IdeToolbar uses dark ink ("File", "Engine")
        CHECK(drv.Click("Classic 98"));
        drv.Settle(2u);
        CHECK(app.themePreset() == guikit::ThemePreset::Classic98);
        CHECK(drv.GetContext().GetTheme().preset == guikit::ThemePreset::Classic98);
        {
            guikit::Color brand_col{128u, 128u, 128u, 0u};
            guikit::Color file_col{128u, 128u, 128u, 0u};
            guikit::Color engine_col{128u, 128u, 128u, 0u};
            for (const guikit::FoundImageMask& fm : drv.RenderedImageMasks()) {
                if (fm.source == numkit::ide::appWordmarkMaskAssetPath()) brand_col = fm.tint;
            }
            for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                if (ft.Text() == "File") file_col = ft.color;
                else if (ft.Text() == "Engine") engine_col = ft.color;
            }
            CHECK(brand_col.a > 0u && brand_col.r >= 240u && brand_col.g >= 240u && brand_col.b >= 240u);
            CHECK(file_col.a > 0u && file_col.r <= 32u && file_col.g <= 32u && file_col.b <= 32u);
            CHECK(engine_col.a > 0u && engine_col.r <= 32u && engine_col.g <= 32u && engine_col.b <= 32u);
        }

        // Submenu stays open across Classic 98 (HeaderBar -6dp) and Pulse Dark (HeaderBar +6dp) without needing re-open
        CHECK(drv.Exists("Pulse Dark"));
        CHECK(drv.Exists("Dark"));
        CHECK(drv.Click("Pulse Dark"));
        drv.Settle(2u);
        CHECK(app.themePreset() == guikit::ThemePreset::Pulse);
        CHECK(drv.GetContext().GetTheme().preset == guikit::ThemePreset::Pulse);
        CHECK(drv.Exists("Pulse Light"));
        CHECK(drv.Exists("Dark"));

        CHECK(drv.Click("Pulse Light"));
        drv.Settle(2u);
        CHECK(app.themePreset() == guikit::ThemePreset::PulseLight);
        CHECK(drv.GetContext().GetTheme().preset == guikit::ThemePreset::PulseLight);
        {
            guikit::Color light_logo_col{128u, 128u, 128u, 0u};
            for (const guikit::FoundImageMask& fm : drv.RenderedImageMasks()) {
                if (fm.source == numkit::ide::appWordmarkMaskAssetPath()) light_logo_col = fm.tint;
            }
            CHECK(light_logo_col.a > 0u && light_logo_col.r <= 60u && light_logo_col.g <= 65u && light_logo_col.b <= 75u);
        }
        CHECK(drv.Exists("Dark"));

        CHECK(drv.Click("Dark"));
        drv.Settle(2u);
        CHECK(app.themePreset() == guikit::ThemePreset::Dark);
        CHECK(drv.GetContext().GetTheme().preset == guikit::ThemePreset::Dark);
        {
            guikit::Color dark_logo_col{0u, 0u, 0u, 0u};
            for (const guikit::FoundImageMask& fm : drv.RenderedImageMasks()) {
                if (fm.source == numkit::ide::appWordmarkMaskAssetPath()) dark_logo_col = fm.tint;
            }
            CHECK(dark_logo_col.a > 0u && dark_logo_col.r >= 200u && dark_logo_col.g >= 200u && dark_logo_col.b >= 200u);
        }
        CHECK(drv.Exists("Classic 98"));

        // Editor Theme nested submenu (independent SyntaxPreset for CodeEditor & Command Window Console!)
        CHECK(app.syntaxPreset() == guikit::SyntaxPreset::Auto);
        CHECK(drv.MoveTo("Editor Theme"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Exists("Auto (Match Preset)"));
        CHECK(drv.Exists("VS Code Dark+"));
        CHECK(drv.Exists("Monokai Pro"));
        CHECK(drv.Exists("One Dark Pro"));
        CHECK(drv.Exists("Solarized Dark"));
        CHECK(drv.Exists("GitHub Light"));
        CHECK(drv.Exists("MATLAB Classic"));

        // Pick MATLAB Classic editor theme under Dark GUI theme -> white code/console surface + Classic MATLAB wavy squiggles!
        CHECK(drv.Click("MATLAB Classic"));
        drv.Settle(2u);
        CHECK(app.themePreset() == guikit::ThemePreset::Dark);
        CHECK(app.syntaxPreset() == guikit::SyntaxPreset::MatlabClassic);
        CHECK(drv.GetContext().GetTheme().preset == guikit::ThemePreset::Dark);
        CHECK(drv.GetContext().GetTheme().syntaxPreset == guikit::SyntaxPreset::MatlabClassic);
        CHECK(drv.GetContext().GetTheme().syntax.editorBg == guikit::SyntaxPalette::MatlabClassic().editorBg);
        CHECK(drv.GetContext().GetTheme().syntax.callSite.underline == guikit::DiagnosticUnderlineStyle::Wavy);
        CHECK(drv.GetContext().GetTheme().syntax.callSite.color == guikit::SyntaxPalette::MatlabClassic().callSite.color);
        CHECK(drv.GetContext().GetTheme().syntax.error.color == guikit::SyntaxPalette::MatlabClassic().error.color);

        // Switching GUI Theme to Nord MUST preserve the explicit MATLAB Classic Editor Theme!
        CHECK(drv.MoveTo("Theme"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Click("Nord"));
        drv.Settle(2u);
        CHECK(app.themePreset() == guikit::ThemePreset::Nord);
        CHECK(app.syntaxPreset() == guikit::SyntaxPreset::MatlabClassic);
        CHECK(drv.GetContext().GetTheme().preset == guikit::ThemePreset::Nord);
        CHECK(drv.GetContext().GetTheme().syntaxPreset == guikit::SyntaxPreset::MatlabClassic);
        CHECK(drv.GetContext().GetTheme().syntax.editorBg == guikit::SyntaxPalette::MatlabClassic().editorBg);

        // Returning Editor Theme to Auto (Match Preset) syncs syntax back to active GUI Theme, then restore Dark
        CHECK(drv.MoveTo("Editor Theme"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Click("Auto (Match Preset)"));
        drv.Settle(2u);
        CHECK(app.syntaxPreset() == guikit::SyntaxPreset::Auto);
        CHECK(drv.GetContext().GetTheme().syntaxPreset == guikit::SyntaxPreset::Auto);
        CHECK(drv.GetContext().GetTheme().syntax == guikit::UiTheme::Nord().syntax);

        // Editor Theme submenu also exposes "Standard Scrollbar" / "Code Minimap" radio items below a separator
        CHECK(app.editorScrollbarMode() == guikit::EditorScrollbarMode::Minimap);
        CHECK(drv.Exists("Standard Scrollbar"));
        CHECK(drv.Exists("Code Minimap"));
        CHECK(drv.Click("Standard Scrollbar"));
        drv.Settle(2u);
        CHECK(app.editorScrollbarMode() == guikit::EditorScrollbarMode::Standard);
        CHECK(drv.Exists("Code Minimap")); // menu stays open via keepOpen = true
        CHECK(drv.Click("Code Minimap"));
        drv.Settle(2u);
        CHECK(app.editorScrollbarMode() == guikit::EditorScrollbarMode::Minimap);

        CHECK(drv.MoveTo("Theme"));
        drv.GetContext().AdvanceTime(0.30);
        drv.Settle(2u);
        CHECK(drv.Click("Dark"));
        drv.Settle(2u);
        CHECK(app.themePreset() == guikit::ThemePreset::Dark);
        if (drv.GetContext().GetOpenPopupId().IsValid()) {
            drv.GetContext().OnKeyDown(guikit::Key::Escape);
            drv.Settle(2u);
        }
        if (drv.GetContext().GetOpenPopupId().IsValid()) {
            drv.GetContext().OnKeyDown(guikit::Key::Escape);
            drv.Settle(2u);
        }

        // Active document filename is centered horizontally inside the HeaderBar (1360 / 2 = 680 dp; DrawTextBox starts at cx = 680 - textW/2)
        const ScriptDocument* active_doc = app.editorPanel().activeDocument();
        CHECK(active_doc != nullptr);
        if (active_doc != nullptr) {
            const guikit::Rect centered_doc_rect = drv.GetBounds(active_doc->title.as_ref());
            CHECK(centered_doc_rect.w > 1.0f && centered_doc_rect.y < 34.0f);
            CHECK(centered_doc_rect.x > 560.0f && centered_doc_rect.x < 680.0f);
        }

        // Entire HeaderBar span (brand left and center filename at x=680, y=17 dp) resolves to Caption
        const guikit::Vec2 caption_pt{680.0f, 17.0f};
        CHECK(drv.GetContext().ResolveWindowHitRegion(logo_rect.Center()) == guikit::WindowHitRegion::Caption);
        CHECK(drv.GetContext().ResolveWindowHitRegion(caption_pt) == guikit::WindowHitRegion::Caption);

        // Clicking caption space invokes startSystemMove; double-clicking toggles maximize/restore
        drv.Click(caption_pt);
        CHECK(move_started);
        drv.DoubleClick(caption_pt);
        CHECK(maximized);
        drv.DoubleClick(caption_pt);
        CHECK(!maximized);

        // Right-edge window controls (1360 dp wide) resolve & dispatch Minimize / Maximize / Restore / Close
        const guikit::Vec2 min_pt{1360.0f - 111.0f, 17.0f};
        const guikit::Vec2 max_pt{1360.0f - 67.0f, 17.0f};
        const guikit::Vec2 cls_pt{1360.0f - 23.0f, 17.0f};
        CHECK(drv.GetContext().ResolveWindowHitRegion(min_pt) == guikit::WindowHitRegion::MinimizeButton);
        CHECK(drv.GetContext().ResolveWindowHitRegion(max_pt) == guikit::WindowHitRegion::MaximizeButton);
        CHECK(drv.GetContext().ResolveWindowHitRegion(cls_pt) == guikit::WindowHitRegion::CloseButton);

        drv.Click(min_pt);
        CHECK(minimized);
        drv.Click(max_pt);
        CHECK(maximized);
        drv.Click(max_pt);
        CHECK(!maximized);
        drv.Click(cls_pt);
        CHECK(close_requested);

        // Native desktop mode: Browse opens native SelectFolder dialog
        drv.Click(drv.GetBounds(app.toolbar().workingDirBar().browseButtonId()).Center());
        CHECK(native_select_folder_called);
        CHECK(!app.folderPicker().IsOpen());

        // Web / Virtual FS mode (supportsFileDialogs == false): Browse opens in-app FolderPickerModal
        native_dialogs = false;
        drv.Settle(2u);
        drv.Click(drv.GetBounds(app.toolbar().workingDirBar().browseButtonId()).Center());
        CHECK(app.folderPicker().IsOpen());
        CHECK(drv.Exists("Choose Working Directory"));
        CHECK(drv.Exists("Select Folder"));
        CHECK(drv.Click("Cancel"));
        CHECK(!app.folderPicker().IsOpen());

        // Server-side title bar fallback keeps menu bar + CWD bar without CSD caption drag region
        csd_enabled = false;
        drv.Settle(2u);
        CHECK(drv.Exists("File"));
        CHECK(drv.Exists("Engine"));
        CHECK(drv.Exists("View"));
        CHECK(drv.Exists("Layout"));
        CHECK(drv.GetBounds(app.toolbar().workingDirBar().browseButtonId()).w > 1.0f);
        CHECK(!drv.Exists("Editor"));             // Flat document tabs: no nested 'Editor' wrapper tab
        CHECK(!drv.Exists("Variable Inspector")); // Flat inspector tabs: no nested wrapper tab
        CHECK(drv.GetContext().ResolveWindowHitRegion(caption_pt) == guikit::WindowHitRegion::Client);

        // ── Test 8: MATLAB-style Typed Dock Isolation (Scripts & Tool Panes) ────
        app.editorPanel().newUntitled("% second script\ny = 2;\n");
        drv.Settle(2u);
        const auto docs = app.editorPanel().documents();
        CHECK(docs.size() >= 2u);
        if (docs.size() >= 2u) {
            const keel::StringRef d0 = docs[docs.size() - 2u]->dock_id.as_ref();
            const keel::StringRef d1 = docs[docs.size() - 1u]->dock_id.as_ref();
            CHECK(app.dockLayout().FindPanelNode(d0) == app.dockLayout().FindPanelNode(d1));

            // Attempting to drag a script tab onto Workspace tab strip must be rejected
            const guikit::Rect doc_tab_r = drv.GetBounds(docs[docs.size() - 1u]->title.as_ref());
            const guikit::Rect ws_tab_r = drv.GetBounds("Workspace");
            const guikit::Rect files_tab_r = drv.GetBounds("Filesystem");
            CHECK(doc_tab_r.w > 1.0f && ws_tab_r.w > 1.0f && files_tab_r.w > 1.0f);

            drv.Drag(doc_tab_r.Center(), ws_tab_r.Center());
            drv.Settle(2u);
            CHECK(app.dockLayout().FindPanelNode(d1) == app.dockLayout().FindPanelNode(d0));
            CHECK(app.dockLayout().FindPanelNode(d1) != app.dockLayout().FindPanelNode("workspace"));

            // Attempting to drag Workspace as a tab onto Current Folder tab strip must be rejected
            drv.Drag(ws_tab_r.Center(), files_tab_r.Center());
            drv.Settle(2u);
            CHECK(app.dockLayout().FindPanelNode("workspace") != app.dockLayout().FindPanelNode("filesystem"));

            // Creating another script always lands as a tab in the scripts dock
            app.editorPanel().newUntitled("% third script\nz = 3;\n");
            drv.Settle(2u);
            const auto docs_after = app.editorPanel().documents();
            CHECK(docs_after.size() == docs.size() + 1u);
            CHECK(app.dockLayout().FindPanelNode(docs_after.back()->dock_id.as_ref()) ==
                  app.dockLayout().FindPanelNode(d0));
        }

        drv.GetContext().SetWindowHostService({});
    }

    // ── Test 9: MATLAB Figure Modal, 1M-Point LOD, Zoom/Pan/Home, Data Tips, All 2D/Polar/3D Charts & Export ──
    {
        CHECK(app.startEngine(numkit_exe.as_ref()));
        CHECK(app.session().isConnected());
        drv.Settle(2u);

        // 9a. Default Figure Mode ("Don't Open Window" + "Modal Dialog"):
        // Evaluating a 1,000,000-point signal populates Figures Preview without popping up a modal;
        // single-clicking the preview card opens the interactive FigurePanel modal!
        CHECK(!app.autoOpenFigures());
        CHECK(app.figuresMode() == IdeSurfaceMode::ModalDialog);
        keel::discard(app.session().eval(
            "close all;\n"
            "N_big = 1000000;\n"
            "x_big = linspace(0, 100, N_big);\n"
            "y_big = sin(x_big * 0.5);\n"
            "y_big(500000) = 42.5;\n"
            "figure('Name', 'Million Signal');\n"
            "plot(x_big, y_big, 'DisplayName', 'Carrier');\n"
            "grid on; title('Big Signal Title'); xlabel('Time (s)'); ylabel('Amp'); legend('show');\n"
        ));
        CHECK(pumpUntil(drv, app, [&]() {
            if (app.session().isBusy() || app.session().figures().size() != 1u) {
                return false;
            }
            const keel::i32 fid = app.session().figures()[0u].node_id;
            return app.figuresPanel().hasPreviewData(fid) &&
                   app.figuresPanel().cardRect(fid).w > 40.0f &&
                   drv.ContainsText("Figure 1:");
        }, 8000ULL));
        CHECK(!app.figuresModal().isOpen());
        CHECK(!drv.ContainsText("1 figure"));

        // 1x accordion header collapses/expands on single click; preview selects on single click and opens modal on double-click
        const keel::i32 first_fid = app.session().figures()[0u].node_id;
        CHECK(app.figuresPanel().isFigureExpanded(first_fid));
        CHECK(app.figuresPanel().headerRect(first_fid).w > 40.0f);
        CHECK(app.figuresPanel().previewRect(first_fid).h > 50.0f);

        drv.Click(app.figuresPanel().headerRect(first_fid).Center());
        drv.Settle(2u);
        CHECK(!app.figuresPanel().isFigureExpanded(first_fid));
        CHECK(app.figuresPanel().cardRect(first_fid).h < 48.0f);
        CHECK(!app.figuresModal().isOpen());

        drv.Click(app.figuresPanel().headerRect(first_fid).Center());
        drv.Settle(2u);
        CHECK(app.figuresPanel().isFigureExpanded(first_fid));
        CHECK(app.figuresPanel().previewRect(first_fid).h > 50.0f);

        drv.Click(app.figuresPanel().previewRect(first_fid).Center());
        drv.Settle(2u);
        CHECK(app.figuresPanel().selectedFigureId() == -1);
        CHECK(!app.figuresModal().isOpen());

        drv.DoubleClick(app.figuresPanel().previewRect(first_fid).Center());
        CHECK(pumpUntil(drv, app, [&]() {
            return app.figuresModal().isOpen() &&
                   app.figuresModal().view().hasFigure() &&
                   !app.figuresModal().view().figureData().axes.empty() &&
                   !app.figuresModal().view().layoutBoxes().empty();
        }, 8000ULL));

        FiguresView& fv = app.figuresModal().view();
        CHECK(drv.ContainsText("Figure 1: Million Signal"));
        CHECK(drv.ContainsText("Big Signal Title"));
        CHECK(drv.ContainsText("Time (s)"));
        CHECK(drv.ContainsText("Carrier"));
        CHECK(!drv.ContainsText("LOD"));

        // Verify hierarchical AddressBar sits right above FigureToolbar ("Figures" > "Figure 1: Million Signal")
        {
            const keel::usize reset_occ = drv.CountText("Reset") > 0u ? (drv.CountText("Reset") - 1u) : 0u;
            const guikit::Rect reset_r = drv.GetBounds("Reset", reset_occ);
            const guikit::Rect exp_r = drv.GetBounds("Export");
            guikit::Rect figs_seg_r{};
            {
                const keel::usize n = drv.CountText("Figures");
                for (keel::usize i = 0u; i < n; ++i) {
                    const guikit::Rect cand = drv.GetBounds("Figures", i);
                    if (cand.y > 60.0f && cand.Bottom() <= reset_r.y + 4.0f &&
                        (figs_seg_r.w <= 0.0f || cand.y > figs_seg_r.y)) {
                        figs_seg_r = cand;
                    }
                }
            }
            CHECK(reset_r.w > 1.0f && exp_r.w > 1.0f && figs_seg_r.w > 1.0f);
            CHECK(keel::abs(reset_r.Center().y - exp_r.Center().y) < 8.0f);
            CHECK(exp_r.x > reset_r.Right());
            CHECK(figs_seg_r.Bottom() <= reset_r.y + 4.0f);
            bool found_addr_fig = false;
            for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                if (ft.Text().starts_with("Figure 1") &&
                    keel::abs(ft.bounds.Center().y - figs_seg_r.Center().y) < 10.0f &&
                    ft.bounds.x > figs_seg_r.Right()) {
                    found_addr_fig = true;
                    break;
                }
            }
            CHECK(found_addr_fig);
        }

        // Verify 1M points were decimated to compact M4 LOD while preserving the exact 42.5 needle spike!
        {
            const FigureViewResponse& fd = fv.figureData();
            CHECK(fd.axes.size() == 1u);
            if (!fd.axes.empty() && !fd.axes[0u].series.empty()) {
                const WireSeriesData& s0 = fd.axes[0u].series[0u];
                CHECK(s0.raw_point_count == 1000000ULL);
                CHECK(s0.decimated);
                CHECK(s0.x.size() < 16000u);
                keel::f64 max_lod_y = -1e9;
                for (keel::usize k = 0u; k < s0.y.size(); ++k) {
                    if (s0.y[k] > max_lod_y) max_lod_y = s0.y[k];
                }
                CHECK(keel::abs(max_lod_y - 42.5) < 1e-6);
            }
        }

        // 9b. Wheel Zoom & Drag Pan inside plot box update engine XLim, and Home button restores full [0, 100]
        {
            const guikit::Rect pr = fv.layoutBoxes()[0u].plotRect;
            const guikit::Vec2 center = pr.Center();
            drv.GetContext().OnMouseMove(center);
            drv.StepFrame();
            drv.GetContext().OnMouseWheel(0.0f, 1.0f);
            drv.StepFrame();
            drv.GetContext().AdvanceTime(0.20); // Trigger debounced LOD commit to engine
            CHECK(pumpUntil(drv, app, [&]() {
                return !fv.interactiveStates().empty() &&
                       (fv.interactiveStates()[0u].xHi - fv.interactiveStates()[0u].xLo) < 90.0;
            }));

            // Drag Pan horizontally
            const keel::f64 x_before_pan = fv.interactiveStates()[0u].xLo;
            drv.Drag(center, {center.x - 80.0f, center.y});
            CHECK(pumpUntil(drv, app, [&]() {
                return !fv.interactiveStates().empty() &&
                       fv.interactiveStates()[0u].xLo > x_before_pan + 1.0;
            }));

            // Click "Reset" button on FigureToolbar -> restores [0, 100]
            const keel::usize reset_occ = drv.CountText("Reset") > 0u ? (drv.CountText("Reset") - 1u) : 0u;
            CHECK(drv.Click("Reset", reset_occ));
            CHECK(pumpUntil(drv, app, [&]() {
                return !fv.interactiveStates().empty() &&
                       keel::abs(fv.interactiveStates()[0u].xLo - 0.0) < 1e-3 &&
                       keel::abs(fv.interactiveStates()[0u].xHi - 100.0) < 1e-3;
            }));
        }

        // 9c. Data Tip tool hovers & pins exact sample coordinate from the 1,000,000-point raw array
        {
            fv.setActiveTool(FigureTool::DataCursor);
            drv.Settle(2u);
            CHECK(fv.activeTool() == FigureTool::DataCursor);
            const guikit::Rect pr = fv.layoutBoxes()[0u].plotRect;
            // Hover on `y = sin(x * 0.5)` at `x = 50` (strictly inside `plotRect`)
            const guikit::Vec2 curve_px{
                pr.x + pr.w * 0.5f,
                guikit::plot::TickEngine::DataToScreenY(
                    0.0,
                    fv.interactiveStates()[0u].yLo,
                    fv.interactiveStates()[0u].yHi,
                    false,
                    false,
                    pr
                )
            };
            drv.GetContext().AdvanceTime(0.6);
            drv.Click(curve_px);
            CHECK(pumpUntil(drv, app, [&]() {
                return !fv.pinnedDataTips().empty();
            }));
            fv.setActiveTool(FigureTool::Pan);
            drv.Settle(1u);
            CHECK(fv.activeTool() == FigureTool::Pan);
        }

        // 9d. Export Figure to PNG and SVG files and verify non-empty valid headers
        {
            auto fig_dir_res = keel::fs_create_temp_dir("nk_fig_exp_");
            CHECK(fig_dir_res.is_ok());
            if (fig_dir_res.is_ok()) {
                const keel::String fig_dir = keel::path_normalize(fig_dir_res.value());
                const keel::String png_path = keel::path_join(fig_dir.as_ref(), "plot.png");
                const keel::String svg_path = keel::path_join(fig_dir.as_ref(), "plot.svg");
                fv.exportToFile(app.session(), FigureExportFormat::Png, png_path.as_ref(), 800u, 600u);
                CHECK(pumpUntil(drv, app, [&]() { return keel::fs_exists(png_path.as_ref()); }));
                fv.exportToFile(app.session(), FigureExportFormat::Svg, svg_path.as_ref(), 800u, 600u);
                CHECK(pumpUntil(drv, app, [&]() { return keel::fs_exists(svg_path.as_ref()); }));

                const auto png_bytes = keel::fs_read_file(png_path.as_ref());
                CHECK(png_bytes.is_ok() && png_bytes.value().size() > 64u);
                if (png_bytes.is_ok() && png_bytes.value().size() >= 4u) {
                    CHECK(png_bytes.value()[0u] == 0x89u && png_bytes.value()[1u] == 0x50u);
                }
                const auto svg_txt = keel::fs_read_text(svg_path.as_ref());
                CHECK(svg_txt.is_ok() && svg_txt.value().as_ref().contains("<svg"));
                keel::discard(keel::fs_remove_all(fig_dir.as_ref()));
            }
        }

        // 9e. Multi-chart Subplot Showcase: Statistical (bar, histogram, boxchart), Matrix/Contour (imagesc, contourf, quiver)
        keel::discard(app.session().eval(
            "clf;\n"
            "subplot(2, 3, 1); bar([3 7 5; 2 6 4]); title('Grouped Bar');\n"
            "subplot(2, 3, 2); histogram(randn(500, 1), 15); title('Hist');\n"
            "subplot(2, 3, 3); boxchart(randn(60, 3)); title('BoxChart');\n"
            "subplot(2, 3, 4); imagesc(magic(8)); colorbar; title('Imagesc');\n"
            "subplot(2, 3, 5); [XC, YC] = meshgrid(linspace(-2, 2, 25)); contourf(XC, YC, XC.*exp(-XC.^2 - YC.^2)); title('Contourf');\n"
            "subplot(2, 3, 6); [XQ, YQ] = meshgrid(-2:1:2); quiver(XQ, YQ, -YQ, XQ); title('Quiver');\n"
            "sgtitle('2D Chart Suite');\n"
        ));
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() &&
                   fv.figureData().axes.size() == 6u &&
                   drv.ContainsText("2D Chart Suite") &&
                   drv.ContainsText("Contourf");
        }, 8000ULL));
        CHECK(drv.ContainsText("Grouped Bar"));
        CHECK(drv.ContainsText("BoxChart"));
        CHECK(drv.ContainsText("Imagesc"));
        CHECK(drv.ContainsText("Quiver"));

        // 9f. Polar Chart (`polarplot`) & Heatmap (`heatmap`)
        keel::discard(app.session().eval(
            "clf; th = linspace(0, 2*pi, 200); polarplot(th, abs(sin(3*th))); title('Polar Rose');\n"
        ));
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() &&
                   !fv.figureData().axes.empty() &&
                   fv.figureData().axes[0u].polar &&
                   drv.ContainsText("Polar Rose");
        }));

        keel::discard(app.session().eval(
            "clf; heatmap(magic(4));\n"
        ));
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() &&
                   !fv.figureData().axes.empty() &&
                   fv.figureData().axes[0u].is_heatmap &&
                   drv.ContainsText("16");
        }));

        // 9g. 3D Surface (`surfc`) + Interactive 3D Camera Orbit Drag
        keel::discard(app.session().eval(
            "clf;\n"
            "[XS, YS] = meshgrid(linspace(-3, 3, 30));\n"
            "ZS = sin(XS) .* cos(YS);\n"
            "surfc(XS, YS, ZS);\n"
            "xlabel('X3'); ylabel('Y3'); zlabel('Z3'); title('3D Surface');\n"
        ));
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() &&
                   !fv.figureData().axes.empty() &&
                   fv.figureData().axes[0u].is_3d &&
                   drv.ContainsText("3D Surface") &&
                   !fv.layoutBoxes().empty();
        }));
        CHECK(drv.ContainsText("X3"));
        CHECK(drv.ContainsText("Y3"));
        CHECK(drv.ContainsText("Z3"));

        {
            const keel::f64 az_before = fv.interactiveStates()[0u].viewAz;
            const guikit::Vec2 c3 = fv.layoutBoxes()[0u].plotRect.Center();
            drv.Drag(c3, {c3.x + 60.0f, c3.y - 30.0f});
            CHECK(pumpUntil(drv, app, [&]() {
                return !fv.interactiveStates().empty() &&
                       keel::abs(fv.interactiveStates()[0u].viewAz - az_before) > 5.0;
            }));
        }

        // Verify Figures Preview cached live thumbnail preview, multi-column layout, aspect ratio, and auto-open toggle
        CHECK(pumpUntil(drv, app, [&]() {
            return app.figuresPanel().cachedPreviewCount() >= 1u;
        }));

        // Close FigurePanel modal and verify multi-column grid in Figures Preview
        app.figuresModal().close();
        drv.Settle(2u);
        CHECK(!app.figuresModal().isOpen());
        CHECK(drv.Exists("1x"));
        CHECK(drv.Exists("16:9"));

        const keel::i32 first_f0 = app.session().figures()[0u].node_id;
        app.figuresPanel().setFigureExpanded(first_f0, false);
        app.figuresPanel().setColumns(2u);
        app.figuresPanel().setAspectRatio(FigurePreviewAspect::Standard4x3);
        keel::discard(app.session().eval("figure('Name', 'Second Signal'); plot(1:20, (1:20).^2);\n"));
        CHECK(pumpUntil(drv, app, [&]() {
            if (app.session().isBusy() || app.session().figures().size() != 2u) {
                return false;
            }
            const keel::i32 f0 = app.session().figures()[0u].node_id;
            const keel::i32 f1 = app.session().figures()[1u].node_id;
            return app.figuresPanel().hasPreviewData(f0) &&
                   app.figuresPanel().hasPreviewData(f1) &&
                   app.figuresPanel().cardRect(f0).w > 30.0f &&
                   app.figuresPanel().cardRect(f1).w > 30.0f;
        }));
        drv.Settle(2u);
        CHECK(!app.figuresModal().isOpen());
        CHECK(drv.Exists("2x"));
        CHECK(drv.Exists("4:3"));
        {
            const keel::i32 f0 = app.session().figures()[0u].node_id;
            const keel::i32 f1 = app.session().figures()[1u].node_id;
            const guikit::Rect r1 = app.figuresPanel().cardRect(f0);
            const guikit::Rect r2 = app.figuresPanel().cardRect(f1);
            CHECK(r1.w > 30.0f && r2.w > 30.0f);
            CHECK(r2.x > r1.x);
            CHECK(keel::abs(r2.y - r1.y) < 4.0f);
            CHECK(keel::abs(r1.w - r2.w) < 2.0f);
            CHECK(keel::abs(r1.h - r2.h) < 4.0f);
            CHECK(app.figuresPanel().previewRect(f0).h > 40.0f);

            // 2x header & Workspace rows are hover-only: single-click neither persists selection nor claims keyboard focus,
            // keeping the active script document unchanged while double-clicking 2x header opens the figure modal.
            const auto* active_doc_before = app.editorPanel().activeDocument();
            if (active_doc_before != nullptr) {
                const guikit::Rect tab_r = drv.GetBounds(active_doc_before->title.as_ref());
                if (tab_r.w > 1.0f) {
                    drv.Click({tab_r.Center().x, tab_r.Bottom() + 50.0f});
                    drv.Settle(2u);
                }
            }

            drv.Click(app.figuresPanel().headerRect(f0).Center());
            drv.Settle(2u);
            CHECK(app.figuresPanel().selectedFigureId() == -1);
            CHECK(!app.figuresModal().isOpen());
            CHECK(!drv.GetContext().GetFocusedId().IsValid());
            CHECK(app.editorPanel().activeDocument() == active_doc_before);

            if (drv.Exists("Value")) {
                const guikit::Rect ws_hdr = drv.GetBounds("Value");
                if (ws_hdr.w > 1.0f) {
                    drv.Click({ws_hdr.Center().x, ws_hdr.Bottom() + 14.0f});
                    drv.Settle(2u);
                    CHECK(!drv.GetContext().GetFocusedId().IsValid());
                    CHECK(app.editorPanel().activeDocument() == active_doc_before);
                }
            }

            drv.DoubleClick(app.figuresPanel().headerRect(f1).Center());
            drv.Settle(2u);
            CHECK(app.figuresModal().isOpen());
            CHECK(app.figuresModal().view().activeFigureId() == f1);
            app.figuresModal().close();
            drv.Settle(2u);
        }
        app.figuresPanel().setColumns(1u);
        drv.Settle(2u);
        CHECK(!app.figuresPanel().isFigureExpanded(first_f0));
        app.figuresPanel().setFigureExpanded(first_f0, true);
        app.figuresPanel().setColumns(2u);
        drv.Settle(2u);

        // Enabling "Open Window" auto-opens FigurePanel modal when a new figure is plotted
        app.setAutoOpenFigures(true);
        keel::discard(app.session().eval("figure('Name', 'Auto Modal'); plot(1:10);\n"));
        CHECK(pumpUntil(drv, app, [&]() {
            return !app.session().isBusy() &&
                   app.session().figures().size() == 3u &&
                   app.figuresModal().isOpen() &&
                   drv.ContainsText("Figure 3: Auto Modal");
        }));

        // Closing all figures steps FigurePanel back to the `Figures` root overview (matching Inspector on `clear`)
        keel::discard(app.session().eval("close all;", true));
        keel::discard(app.session().requestFigureList());
        CHECK(pumpUntil(drv, app, [&]() {
            return app.session().figures().empty() &&
                   app.figuresModal().isOpen() &&
                   app.figuresModal().view().isOverview() &&
                   app.figuresPanel().cachedPreviewCount() == 0u;
        }));
        app.figuresModal().close();
        app.setAutoOpenFigures(false);
        drv.Settle(2u);
        CHECK(!app.figuresModal().isOpen());

        // ── `imshow` + `hold on` + `plot('+r')` + `text(...)` full pipeline parity (grayscale LUT, tight manual limits, hidden-axes overlay) ──
        {
            keel::discard(app.session().eval(
                "bw = false(30, 40); bw(10:20, 15:25) = true;\n"
                "figure; imshow(bw); hold on;\n"
                "plot(20, 15, '+r', 'MarkerSize', 10);\n"
                "text(22, 13, 'S=121', 'Color', 'r', 'FontSize', 10);\n"
            ));
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().isBusy() || app.session().figures().size() != 1u) {
                    return false;
                }
                const keel::i32 fid = app.session().figures()[0u].node_id;
                return app.figuresPanel().hasPreviewData(fid);
            }));

            const keel::i32 im_fid = app.session().figures()[0u].node_id;
            drv.DoubleClick(app.figuresPanel().previewRect(im_fid).Center());
            CHECK(pumpUntil(drv, app, [&]() {
                return app.figuresModal().isOpen() &&
                       app.figuresModal().view().hasFigure() &&
                       !app.figuresModal().view().figureData().axes.empty();
            }));

            const FigureViewResponse& im_fd = app.figuresModal().view().figureData();
            const WireAxesData& im_ax = im_fd.axes[0u];
            CHECK(!im_ax.visible);
            CHECK(keel::abs(im_ax.x_lo - 0.5) < 1e-6 && keel::abs(im_ax.x_hi - 40.5) < 1e-6);
            CHECK(keel::abs(im_ax.y_lo - 0.5) < 1e-6 && keel::abs(im_ax.y_hi - 30.5) < 1e-6);
            CHECK(im_ax.colormap_lut.size() == 256u);
            CHECK(im_ax.colormap_lut[0u].r == 0u && im_ax.colormap_lut[0u].g == 0u && im_ax.colormap_lut[0u].b == 0u);
            CHECK(im_ax.colormap_lut[255u].r == 255u && im_ax.colormap_lut[255u].g == 255u && im_ax.colormap_lut[255u].b == 255u);
            CHECK(im_ax.series.size() == 3u);

            keel::Arena im_arena(256u * 1024u);
            const guikit::plot::FigureSceneView im_scene = EngineFigureHost::projectWireFigure(im_fd, im_arena);
            const keel::String im_svg = guikit::plot::FigureExporter::RenderSvg(im_scene, 480u, 360u);
            CHECK(im_svg.as_ref().contains("S=121"));
            CHECK(im_svg.as_ref().contains("#ff0000"));
            if (auto png_tmp = keel::fs_create_temp_dir("nk_im_png_"); png_tmp.is_ok()) {
                const keel::String png_path = keel::path_join(png_tmp.value().as_ref(), "im_overlay.png");
                CHECK(guikit::plot::FigureExporter::SavePngToFile(im_scene, png_path.as_ref(), 480u, 360u));
                keel::discard(keel::fs_remove_all(png_tmp.value().as_ref()));
            }

            // Zoom in then issue ResetView via worker IPC — tight imshow bounds [0.5, 40.5] x [0.5, 30.5] must be restored
            // even with `hold on; plot(...)` markers present.
            const keel::i32 im_ax_id = im_ax.node_id;
            keel::discard(app.session().eval("xlim([10 30]); ylim([8 22]);", true));
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy();
            }));
            FigureInteractRequest rst_req;
            rst_req.kind = FigureInteractKind::ResetView;
            rst_req.fig_node_id = im_fid;
            rst_req.axes_node_id = im_ax_id;
            bool rst_done = false;
            bool rst_ok = false;
            keel::discard(app.session().figureInteract(rst_req, [&](keel::u32, FigureInteractResponse r) {
                rst_done = true;
                rst_ok = r.ok;
            }));
            CHECK(pumpUntil(drv, app, [&]() { return rst_done; }));
            CHECK(rst_ok);
            FigureViewRequest vreq;
            vreq.fig_node_id = im_fid;
            bool view_done = false;
            FigureViewResponse rst_fd;
            keel::discard(app.session().queryFigureView(vreq, [&](keel::u32, bool ok, FigureViewResponse r, keel::StringRef) {
                view_done = ok && r.ok;
                rst_fd = keel::move(r);
            }));
            CHECK(pumpUntil(drv, app, [&]() { return view_done; }));
            CHECK(!rst_fd.axes.empty());
            if (!rst_fd.axes.empty()) {
                CHECK(keel::abs(rst_fd.axes[0u].x_lo - 0.5) < 1e-6 && keel::abs(rst_fd.axes[0u].x_hi - 40.5) < 1e-6);
                CHECK(keel::abs(rst_fd.axes[0u].y_lo - 0.5) < 1e-6 && keel::abs(rst_fd.axes[0u].y_hi - 30.5) < 1e-6);
            }

            // int16 grayscale imshow CLim defaults to [-32768, 32767]
            keel::discard(app.session().eval("im16 = int16(zeros(10, 12)); figure; imshow(im16);", true));
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() && app.session().figures().size() == 2u;
            }));
            const keel::i32 im16_fid = app.session().figures()[1u].node_id;
            FigureViewRequest vreq16;
            vreq16.fig_node_id = im16_fid;
            bool view16_done = false;
            FigureViewResponse im16_fd;
            keel::discard(app.session().queryFigureView(vreq16, [&](keel::u32, bool ok, FigureViewResponse r, keel::StringRef) {
                view16_done = ok && r.ok;
                im16_fd = keel::move(r);
            }));
            CHECK(pumpUntil(drv, app, [&]() { return view16_done; }));
            CHECK(!im16_fd.axes.empty());
            if (!im16_fd.axes.empty()) {
                CHECK(keel::abs(im16_fd.axes[0u].c_lo - (-32768.0)) < 1e-6);
                CHECK(keel::abs(im16_fd.axes[0u].c_hi - 32767.0) < 1e-6);
            }

            app.figuresModal().close();
            keel::discard(app.session().eval("close all; clear bw im16;", true));
            keel::discard(app.session().requestFigureList());
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() && app.session().figures().empty();
            }));
        }

        // ── Current Folder: unified toolbar, `..` parent row, New File/Folder, Show/Sort/Group & RMB menu ──
        if (auto tmp_res = keel::fs_create_temp_dir("nk_cf_"); tmp_res.is_ok()) {
            const keel::String orig_cwd = keel::String::from(app.session().cwd());
            const keel::String tmp_root = keel::path_normalize(tmp_res.value().as_ref());
            keel::discard(keel::fs_write_text(keel::path_join(tmp_root.as_ref(), "alpha.m").as_ref(), "x = 1;\n"));
            keel::discard(keel::fs_write_text(keel::path_join(tmp_root.as_ref(), "notes.txt").as_ref(), "hello\n"));

            keel::discard(app.session().setCwd(tmp_root.as_ref()));
            CHECK(pumpUntil(drv, app, [&]() {
                return app.filesystemPanel().displayedPath() == tmp_root.as_ref() &&
                       drv.Exists("alpha.m") &&
                       drv.Exists("..");
            }));

            // Unified single-row toolbar: no separate "+ New Script" row; Filter + action icons share one y-band
            CHECK(!drv.Exists("New Script"));
            CHECK(app.filesystemPanel().newFileButtonId().IsValid());
            CHECK(app.filesystemPanel().newFolderButtonId().IsValid());
            CHECK(app.filesystemPanel().refreshButtonId().IsValid());
            {
                const guikit::Rect ff_r = drv.GetBounds("Filter files...");
                const guikit::Rect nf_r = drv.GetBounds(app.filesystemPanel().newFileButtonId());
                const guikit::Rect nd_r = drv.GetBounds(app.filesystemPanel().newFolderButtonId());
                CHECK(ff_r.w > 1.0f && nf_r.w > 1.0f && nd_r.w > 1.0f);
                CHECK(keel::abs(ff_r.Center().y - nf_r.Center().y) < 6.0f);
                CHECK(keel::abs(ff_r.Center().y - nd_r.Center().y) < 6.0f);
            }

            // Create New Folder via toolbar button -> "sub_work" appears below pinned ".."
            drv.Click(drv.GetBounds(app.filesystemPanel().newFolderButtonId()).Center());
            drv.Settle(2u);
            CHECK(drv.Exists("Create New Folder"));
            drv.PressKey(guikit::Key::Backspace);
            drv.TypeText("sub_work");
            drv.PressKey(guikit::Key::Enter);
            drv.Settle(2u);
            CHECK(drv.Exists("sub_work"));
            CHECK(drv.GetBounds("..").y < drv.GetBounds("sub_work").y);

            // Double-click "sub_work" to enter subfolder, create New File inside it, then double-click ".." to go up
            const keel::String sub_dir = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "sub_work").as_ref());
            drv.GetContext().AdvanceTime(0.6);
            drv.DoubleClick(drv.GetBounds("sub_work").Center());
            CHECK(pumpUntil(drv, app, [&]() {
                return app.filesystemPanel().displayedPath() == sub_dir.as_ref() &&
                       !drv.Exists("alpha.m") &&
                       drv.Exists("..");
            }));

            drv.Click(drv.GetBounds(app.filesystemPanel().newFileButtonId()).Center());
            drv.Settle(2u);
            CHECK(drv.Exists("Create New File"));
            drv.PressKey(guikit::Key::Backspace);
            drv.TypeText("inside_sub.m");
            drv.PressKey(guikit::Key::Enter);
            drv.Settle(2u);
            CHECK(drv.Exists("inside_sub.m"));

            // Double-clicking ".." navigates back up to tmp_root
            drv.GetContext().AdvanceTime(0.6);
            drv.DoubleClick(drv.GetBounds("..").Center());
            CHECK(pumpUntil(drv, app, [&]() {
                return app.filesystemPanel().displayedPath() == tmp_root.as_ref() &&
                       drv.Exists("alpha.m") &&
                       drv.Exists("sub_work");
            }));

            // Persistent "Name" sticky header is always visible at the top of Current Folder:
            // LMB click toggles sort direction; RMB click opens Show / Sort / Group By header menu
            const guikit::Rect tb = app.filesystemPanel().treeBounds();
            CHECK(tb.w > 40.0f && tb.h > 80.0f);
            const guikit::Vec2 cf_hdr_pt{tb.x + 40.0f, tb.y + 12.0f};
            CHECK(app.filesystemPanel().sortAscending());
            drv.Click(cf_hdr_pt);
            drv.Settle(2u);
            CHECK(!app.filesystemPanel().sortAscending());
            drv.Click(cf_hdr_pt);
            drv.Settle(2u);
            CHECK(app.filesystemPanel().sortAscending());

            drv.RightClick(cf_hdr_pt);
            drv.Settle(2u);
            CHECK(drv.Exists("Show"));
            CHECK(drv.Exists("Sort"));
            CHECK(drv.Exists("Group By"));
            CHECK(!drv.Exists("Open Working Directory in Explorer"));
            CHECK(!drv.Exists("Indicate Files Not on Path"));
            CHECK(!drv.Exists("Source Control"));

            // Hover "Show" in header menu -> verify Date Modified / Type / Size / Hidden Files (NO Preview / Source Control)
            CHECK(drv.MoveTo("Show"));
            drv.GetContext().AdvanceTime(0.30);
            drv.Settle(2u);
            CHECK(drv.Exists("Date Modified"));
            CHECK(drv.Exists("Type"));
            CHECK(drv.Exists("Size"));
            CHECK(drv.Exists("Hidden Files"));
            CHECK(!drv.Exists("Preview"));
            CHECK(!drv.Exists("Source Control"));
            CHECK(drv.Click("Type"));
            CHECK(drv.CountText("Size") >= 2u);
            drv.Click(drv.GetBounds("Size", drv.CountText("Size") - 1u).Center());
            CHECK(app.filesystemPanel().showType());
            CHECK(app.filesystemPanel().showSize());
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            if (drv.GetContext().GetOpenPopupId().IsValid()) {
                drv.PressKey(guikit::Key::Escape);
                drv.Settle(2u);
            }

            // Right-clicking empty body space below files opens full folder menu (Explorer, New File/Folder, Show, Sort By, Group By)
            drv.RightClick({tb.x + tb.w * 0.5f, tb.Bottom() - 16.0f});
            drv.Settle(2u);
            CHECK(drv.Exists("Open Working Directory in Explorer"));
            CHECK(drv.Exists("New File..."));
            CHECK(drv.Exists("New Folder..."));
            CHECK(drv.Exists("Show"));
            CHECK(drv.Exists("Sort By"));
            CHECK(drv.Exists("Group By"));
            CHECK(!drv.Exists("Indicate Files Not on Path"));
            CHECK(!drv.Exists("Add to Path"));
            CHECK(!drv.Exists("Source Control"));
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);

            // Multi-column cells render Type & Size, and Group By -> Type keeps ".." pinned above groups
            CHECK(drv.Exists("Folder"));
            CHECK(drv.Exists("M Script"));
            app.filesystemPanel().setGroupMode(FilesystemGroupMode::Type);
            drv.Settle(2u);
            CHECK(drv.Exists("Folders"));
            CHECK(drv.Exists("Scripts"));
            CHECK(drv.GetBounds("..").y < drv.GetBounds("Folders").y);

            app.filesystemPanel().setGroupMode(FilesystemGroupMode::None);
            app.filesystemPanel().setShowType(false);
            app.filesystemPanel().setShowSize(false);
            if (!orig_cwd.empty()) {
                keel::discard(app.session().setCwd(orig_cwd.as_ref()));
                keel::discard(pumpUntil(drv, app, [&]() {
                    return app.filesystemPanel().displayedPath() == orig_cwd.as_ref();
                }));
            }
            keel::discard(keel::fs_remove_all(tmp_root.as_ref()));
        }

        // Empty `Enter` in Command Window commits a new `>> ` line without busy IPC eval,
        // and interactive command submission echoes once (no duplicate echo).
        {
            const guikit::Rect cw_rect = drv.GetBounds(app.terminalPanel().terminalId());
            CHECK(cw_rect.w > 20.0f && cw_rect.h > 20.0f);
            drv.Click({cw_rect.x + 36.0f, cw_rect.y + 24.0f});
            const keel::usize lines_before = app.session().consoleBuffer().LineCount();
            const keel::usize hist_before = app.session().consoleBuffer().History().size();
            drv.PressKey(guikit::Key::Enter);
            drv.Settle(2u);
            CHECK(!app.session().isBusy());
            CHECK(app.session().consoleBuffer().LineCount() == lines_before + 1u);
            CHECK(app.session().consoleBuffer().History().size() == hist_before);

            const keel::u64 gen_before = app.session().workspaceGeneration();
            drv.TypeText("z_echo_once = 77;");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() && app.session().workspaceGeneration() > gen_before;
            }));
            keel::usize echo_hits = 0u;
            for (keel::usize li = 0u; li < app.session().consoleBuffer().LineCount(); ++li) {
                if (app.session().consoleBuffer().Line(li).text.as_ref() == "z_echo_once = 77;") {
                    ++echo_hits;
                }
            }
            CHECK(echo_hits == 1u);
        }

        // Cross-file script -> function error formats full stack in console & preserves per-frame file origins
        {
            auto err_dir_res = keel::fs_create_temp_dir("nk_ide_e2e_err_");
            CHECK(err_dir_res.is_ok());
            if (err_dir_res.is_ok()) {
                const keel::String err_dir = err_dir_res.value().clone();
                const keel::String prev_cwd_restore = keel::String::from(app.session().cwd());
                const keel::String callee_p = keel::path_join(err_dir.as_ref(), "e2e_callee_fn.m");
                const keel::String caller_p = keel::path_join(err_dir.as_ref(), "e2e_caller_main.m");
                CHECK(keel::fs_write_text(
                    callee_p.as_ref(),
                    "function out = e2e_callee_fn(v, w)\n"
                    "a = v + 1;\n"
                    "b = a + w;\n"
                    "out = missing_fn_e2e_xyz(b); % trailing comment\n"
                    "end\n"
                ).is_ok());
                // Multi-line `...` call on lines 2..3 verifies that stack frame attributes the call head (line 2, col 5),
                // NOT the trailing continuation argument on line 3!
                CHECK(keel::fs_write_text(
                    caller_p.as_ref(),
                    "k = 42;\n"
                    "r = e2e_callee_fn(k, ...\n"
                    "                  10);\n"
                ).is_ok());

                CHECK(app.editorPanel().openFile(caller_p.as_ref()));
                drv.Settle(2u);
                const keel::u64 err_rev_before = app.session().evalErrorRevision();
                app.editorPanel().runActiveScript(app.session(), false);
                CHECK(pumpUntil(drv, app, [&]() {
                    return !app.session().isBusy() && app.session().evalErrorRevision() > err_rev_before;
                }));
                drv.Settle(2u);

                const EvalResponse& er = app.session().lastEvalResponse();
                CHECK(!er.ok);
                CHECK(er.error_stack.size() >= 2u);
                if (er.error_stack.size() >= 2u) {
                    CHECK(er.error_stack[0u].function_name == "e2e_callee_fn");
                    CHECK(er.error_stack[0u].line == 4u);
                    CHECK(er.error_stack[0u].col == 7u);
                    CHECK(er.error_stack[1u].function_name == "<script>");
                    CHECK(er.error_stack[1u].line == 2u);
                    CHECK(er.error_stack[1u].col == 5u);
                }

                bool saw_callee_header = false;
                bool saw_caller_stack = false;
                bool header_has_structured_loc = false;
                for (keel::usize li = 0u; li < app.session().consoleBuffer().LineCount(); ++li) {
                    const guikit::ConsoleLine& cln = app.session().consoleBuffer().Line(li);
                    const keel::StringRef ln = cln.text.as_ref();
                    if (ln.find("Error: e2e_callee_fn.m (line 4") != keel::kInvalidIndex) {
                        saw_callee_header = true;
                        header_has_structured_loc =
                            !cln.locations.empty() && cln.locations[0u].line == 4u && !cln.locations[0u].file.empty();
                    }
                    if (ln.find("in <script> (") != keel::kInvalidIndex &&
                        ln.find("e2e_caller_main.m:2)") != keel::kInvalidIndex) {
                        saw_caller_stack = true;
                    }
                }
                CHECK(saw_callee_header);
                CHECK(saw_caller_stack);
                CHECK(header_has_structured_loc);

                // Evaluating a quick REPL inspection expression (`1 + 1`) succeeds (`lastEvalResponse().ok == true`)
                // WITHOUT wiping `lastScriptErrorResponse()` so opening `e2e_callee_fn.m` still highlights the runtime error!
                keel::discard(app.session().eval("1 + 1"));
                CHECK(pumpUntil(drv, app, [&]() {
                    return !app.session().isBusy() && app.session().lastEvalResponse().ok;
                }));
                CHECK(!app.session().lastScriptErrorResponse().ok);

                // Clicking the abbreviated header `Error: e2e_callee_fn.m (line 4, ...)` in Command Window
                // un-expands a maximized Command Window, opens `e2e_callee_fn.m` in its own dedicated tab, and jumps to line 4!
                const keel::usize docs_before_click = app.editorPanel().documentCount();
                keel::discard(app.dockLayout().ExpandPanel("terminal"));
                drv.Settle(2u);
                CHECK(app.dockLayout().IsPanelExpanded("terminal"));

                guikit::Rect err_hdr_rect{};
                for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                    if (ft.Text().find("Error: e2e_callee_fn.m (line 4") != keel::StringRef::npos) {
                        err_hdr_rect = ft.bounds;
                        break;
                    }
                }
                CHECK(err_hdr_rect.w > 20.0f);
                if (err_hdr_rect.w > 20.0f) {
                    // Probe inside `"e2e_callee_fn.m (line 4..."` right after `"Error: "`
                    const guikit::Vec2 callee_click_pt{
                        err_hdr_rect.x + 96.0f,
                        err_hdr_rect.Center().y
                    };
                    drv.Click(callee_click_pt);
                    drv.Settle(3u);

                    CHECK(!app.dockLayout().HasExpandedPanel());
                    CHECK(app.editorPanel().documentCount() == docs_before_click + 1u);
                    ScriptDocument* opened_callee = app.editorPanel().activeDocument();
                    CHECK(opened_callee != nullptr);
                    if (opened_callee != nullptr) {
                        CHECK(opened_callee->title.as_ref() == "e2e_callee_fn.m");
                        CHECK(opened_callee->cursor_line == 4u);
                        CHECK(app.dockLayout().IsPanelActive(opened_callee->dock_id.as_ref()));
                        // Runtime error count ("1" in red) is rendered in CodeEditor's bottom status bar (no redundant top banner),
                        // and survived the earlier REPL `1 + 1` command!
                        CHECK(!drv.ContainsText("error(s)"));
                        const auto hasRedStatusErrorCount = [&]() {
                            for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                                if (ft.Text() == "1" &&
                                    ft.color.r > ft.color.g + 80u &&
                                    ft.color.r > ft.color.b + 80u) {
                                    return true;
                                }
                            }
                            return false;
                        };
                        CHECK(hasRedStatusErrorCount());

                        // Editing `e2e_callee_fn.m` immediately dismisses the stale runtime error marker!
                        opened_callee->text_doc.SetText(
                            "function out = e2e_callee_fn(v, w)\n"
                            "a = v + 1;\n"
                            "b = a + w;\n"
                            "out = b;\n"
                            "end\n"
                        );
                        drv.Settle(2u);
                        CHECK(!hasRedStatusErrorCount());
                    }
                }

                // Clicking caller stack frame `in <script> (.../e2e_caller_main.m:2)` activates existing tab at line 2 WITHOUT duplicating tabs!
                app.session().consoleBuffer().ScrollToBottom();
                drv.Settle(2u);
                const keel::usize docs_with_callee = app.editorPanel().documentCount();
                guikit::Rect caller_frame_rect{};
                for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                    if (ft.Text().find("e2e_caller_main.m:2)") != keel::StringRef::npos) {
                        caller_frame_rect = ft.bounds;
                        break;
                    }
                }
                CHECK(caller_frame_rect.w > 20.0f);
                if (caller_frame_rect.w > 20.0f) {
                    const guikit::Vec2 caller_click_pt{
                        caller_frame_rect.Right() - 24.0f,
                        caller_frame_rect.Center().y
                    };
                    drv.Click(caller_click_pt);
                    drv.Settle(3u);

                    CHECK(app.editorPanel().documentCount() == docs_with_callee);
                    const ScriptDocument* active_caller = app.editorPanel().activeDocument();
                    CHECK(active_caller != nullptr);
                    if (active_caller != nullptr) {
                        CHECK(active_caller->title.as_ref() == "e2e_caller_main.m");
                        CHECK(active_caller->cursor_line == 2u);
                        CHECK(app.dockLayout().IsPanelActive(active_caller->dock_id.as_ref()));
                        // Caller frame uses Info + Dashed call-site decoration (0 errors in caller's own status bar!)
                        bool caller_has_red_err = false;
                        for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                            if (ft.Text() == "1" &&
                                ft.color.r > ft.color.g + 80u &&
                                ft.color.r > ft.color.b + 80u) {
                                caller_has_red_err = true;
                                break;
                            }
                        }
                        CHECK(!caller_has_red_err);

                        // Live theme switch to Light renders CallSite dashed underline & tooltip cleanly without re-running!
                        const guikit::ThemePreset saved_preset = app.themePreset();
                        app.setThemePreset(guikit::ThemePreset::Light);
                        drv.Settle(2u);
                        guikit::Rect call_tok_rect{};
                        for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                            if (ft.Text().find("e2e_callee_fn(k,") != keel::StringRef::npos) {
                                call_tok_rect = ft.bounds;
                                break;
                            }
                        }
                        if (call_tok_rect.w <= 1.0f) {
                            for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                                if (ft.Text() == "e2e_callee_fn") {
                                    call_tok_rect = ft.bounds;
                                    break;
                                }
                            }
                        }
                        CHECK(call_tok_rect.w > 1.0f);
                        if (call_tok_rect.w > 1.0f) {
                            const keel::f32 hover_x = (call_tok_rect.w > 90.0f)
                                ? (call_tok_rect.x + 60.0f)
                                : call_tok_rect.Center().x;
                            drv.MoveTo({hover_x, call_tok_rect.Center().y});
                            drv.Settle(2u);
                            CHECK(drv.ContainsText("[CallSite]"));
                        }
                        app.setThemePreset(saved_preset);
                        drv.Settle(2u);
                    }
                }

                // Clicking a console link to a deleted/missing file displays a `Cannot Open Script` Danger Toast!
                guikit::ClearToasts(drv.GetContext());
                app.session().consoleBuffer().AppendError("  in ghost_fn (C:/nonexistent_nk_dir_xyz/ghost_missing_file.m:12)");
                app.session().consoleBuffer().ScrollToBottom();
                drv.Settle(2u);
                guikit::Rect ghost_rect{};
                for (const guikit::FoundText& ft : drv.RenderedTexts()) {
                    if (ft.Text().find("ghost_missing_file.m:12)") != keel::StringRef::npos) {
                        ghost_rect = ft.bounds;
                        break;
                    }
                }
                CHECK(ghost_rect.w > 20.0f);
                if (ghost_rect.w > 20.0f) {
                    drv.Click({ghost_rect.Right() - 24.0f, ghost_rect.Center().y});
                    drv.Settle(2u);
                    CHECK(guikit::GetActiveToastCount(drv.GetContext()) >= 1u);
                    CHECK(drv.Exists("Cannot Open Script"));
                }
                guikit::ClearToasts(drv.GetContext());

                if (!prev_cwd_restore.empty() && keel::fs_is_dir(prev_cwd_restore.as_ref())) {
                    keel::discard(app.session().setCwd(prev_cwd_restore.as_ref()));
                    CHECK(pumpUntil(drv, app, [&]() {
                        return keel::fs_same_file(app.session().cwd(), prev_cwd_restore.as_ref());
                    }));
                }
                keel::discard(keel::fs_remove_all(err_dir.as_ref()));
            }
        }

        // Script Editor Find / Replace overlay: Ctrl+V paste, Replace All, and Ctrl+S save via FocusWithin
        {
            auto sr_dir_res = keel::fs_create_temp_dir("nk_ide_find_paste_");
            CHECK(sr_dir_res.is_ok());
            if (sr_dir_res.is_ok()) {
                const keel::String sr_dir = sr_dir_res.value().clone();
                const keel::String script_p = keel::path_join(sr_dir.as_ref(), "find_paste_demo.m");
                const keel::StringRef orig_code =
                    "nk_sig_val = 10;\n"
                    "nk_out_val = nk_sig_val + 20;\n";
                CHECK(keel::fs_write_text(script_p.as_ref(), orig_code).is_ok());

                CHECK(app.editorPanel().openFile(script_p.as_ref()));
                drv.Settle(3u);

                const auto code_line_r = drv.FindContainingText("nk_sig_val");
                CHECK(code_line_r.has_value());
                if (code_line_r.has_value()) {
                    drv.Click(code_line_r->Center());
                    drv.Settle(2u);

                    // Open Find (Ctrl+F) and paste "nk_sig_val" via Ctrl+V without mutating script
                    drv.PressKey(guikit::Key::F, {.ctrl = true});
                    drv.Settle(2u);
                    drv.GetContext().SetClipboardText("nk_sig_val");
                    drv.PressKey(guikit::Key::V, {.ctrl = true});
                    drv.Settle(2u);
                    CHECK(drv.Exists("1/2") || drv.Exists("2/2"));
                    const ScriptDocument* active_doc = app.editorPanel().activeDocument();
                    CHECK(active_doc != nullptr);
                    if (active_doc != nullptr) {
                        CHECK(active_doc->text_doc.ToString().as_ref() == orig_code);
                    }

                    // Open Replace (Ctrl+H -> focuses Replace since Find is non-empty), paste "nk_gain", Replace All
                    drv.PressKey(guikit::Key::H, {.ctrl = true});
                    drv.Settle(2u);
                    drv.GetContext().SetClipboardText("nk_gain");
                    drv.PressKey(guikit::Key::V, {.ctrl = true});
                    drv.Settle(2u);
                    drv.PressKey(guikit::Key::Enter, {.ctrl = true, .alt = true});
                    drv.Settle(2u);

                    // While focus is STILL inside Replace InputField, Ctrl+S saves script via composite FocusWithin!
                    drv.PressKey(guikit::Key::S, {.ctrl = true});
                    drv.Settle(2u);
                    if (active_doc != nullptr) {
                        CHECK(!active_doc->isDirty());
                    }
                    const auto disk_res = keel::fs_read_text(script_p.as_ref());
                    CHECK(disk_res.is_ok());
                    if (disk_res.is_ok()) {
                        CHECK(disk_res.value().as_ref() ==
                              "nk_gain = 10;\n"
                              "nk_out_val = nk_gain + 20;\n");
                    }

                    // Escape closes Find/Replace overlay and restores direct focus to editor
                    drv.PressKey(guikit::Key::Escape);
                    drv.Settle(2u);
                    CHECK(!drv.Exists("Aa"));
                }

                keel::discard(keel::fs_remove_all(sr_dir.as_ref()));
            }
        }

        // Command Window (Console) Find AnchoredOverlay: Ctrl+F -> Ctrl+V paste searches transcript without polluting REPL prompt
        {
            const guikit::Rect cw_rect = drv.GetBounds(app.terminalPanel().terminalId());
            CHECK(cw_rect.w > 20.0f && cw_rect.h > 20.0f);
            drv.Click({cw_rect.x + 36.0f, cw_rect.y + 24.0f});
            drv.Settle(2u);

            app.session().consoleBuffer().ClearInput();
            drv.TypeText("draft_cmd = 99");
            CHECK(app.session().consoleBuffer().Input() == "draft_cmd = 99");

            drv.PressKey(guikit::Key::F, {.ctrl = true});
            drv.Settle(2u);
            drv.GetContext().SetClipboardText("z_echo_once");
            drv.PressKey(guikit::Key::V, {.ctrl = true});
            drv.Settle(2u);
            CHECK(app.session().consoleBuffer().Input() == "draft_cmd = 99");
            CHECK(drv.ContainsText("/"));

            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            app.session().consoleBuffer().ClearInput();
        }

        // Platform-pure file-manager reveal service + kernel-backed fs_same_file tab deduplication
        {
            CHECK(!guikit::SupportsFileManagerReveal(drv.GetContext()));
            CHECK(!guikit::RevealInFileManager(drv.GetContext(), "probe.m", true));

            keel::String revealed_path;
            bool revealed_select = false;
            guikit::WindowHostService host_svc{};
            host_svc.supportsFileManagerReveal = []() { return true; };
            host_svc.revealInFileManager = [&](keel::StringRef p, bool sel) {
                revealed_path = keel::String::from(p);
                revealed_select = sel;
                return !p.empty();
            };
            drv.GetContext().SetWindowHostService(keel::move(host_svc));
            CHECK(guikit::SupportsFileManagerReveal(drv.GetContext()));
            CHECK(guikit::RevealInFileManager(drv.GetContext(), "C:/workspace/demo.m", true));
            CHECK(revealed_path.as_ref() == "C:/workspace/demo.m");
            CHECK(revealed_select);
            CHECK(guikit::RevealInFileManager(drv.GetContext(), "C:/workspace", false));
            CHECK(revealed_path.as_ref() == "C:/workspace");
            CHECK(!revealed_select);

            auto tmp_res = keel::fs_create_temp_dir("nk_ide_dedup_");
            CHECK(tmp_res.is_ok());
            if (tmp_res.is_ok()) {
                const keel::String dedup_dir = tmp_res.value().clone();
                const keel::StringRef dedup_dir_name = keel::path_basename(dedup_dir.as_ref());
                const keel::String canon_file = keel::path_join(dedup_dir.as_ref(), "dedup_probe.m");
                CHECK(keel::fs_write_text(canon_file.as_ref(), "x = 1;\ny = 2;\n").is_ok());

                CHECK(app.openScriptLocation(canon_file.as_ref(), 1u, 1u));
                const keel::usize count_after_open = app.editorPanel().documentCount();
                const keel::String alt_rel = keel::format("{}/../{}/dedup_probe.m", dedup_dir.as_ref(), dedup_dir_name);
                CHECK(keel::fs_same_file(canon_file.as_ref(), alt_rel.as_ref()));
                CHECK(app.openScriptLocation(alt_rel.as_ref(), 2u, 1u));
                CHECK(app.editorPanel().documentCount() == count_after_open);

                keel::discard(keel::fs_remove_all(dedup_dir.as_ref()));
            }
        }

        // End-to-end IDE session persistence (themes, working directory, open files + cursor/breakpoints, dock layout & split ratios, window geometry, destructor flush)
        {
            auto sess_tmp = keel::fs_create_temp_dir("nk_ide_session_");
            CHECK(sess_tmp.is_ok());
            if (sess_tmp.is_ok()) {
                const keel::String sess_root = sess_tmp.value().clone();
                const keel::String sub_cwd = keel::path_join(sess_root.as_ref(), "work_sub");
                CHECK(keel::fs_create_dirs(sub_cwd.as_ref()).is_ok());

                const keel::String file_a = keel::path_join(sub_cwd.as_ref(), "alpha.m");
                const keel::String file_b = keel::path_join(sub_cwd.as_ref(), "beta.m");
                const keel::String file_vanish = keel::path_join(sub_cwd.as_ref(), "vanish.m");
                const keel::String session_json = keel::path_join(sess_root.as_ref(), "cfg", "ide_session.json");

                CHECK(keel::fs_write_text(file_a.as_ref(), "a1 = 10;\na2 = 20;\n").is_ok());
                CHECK(keel::fs_write_text(file_b.as_ref(), "b1 = 1;\nb2 = 2;\n  b3 = b1 + b2;\nb4 = 4;\n").is_ok());
                CHECK(keel::fs_write_text(file_vanish.as_ref(), "v = 99;\n").is_ok());

                keel::String doc_a_id;
                keel::String doc_b_id;
                {
                    IdeApp app1;
                    app1.setSessionFilePath(session_json.as_ref());
                    CHECK(app1.startEngine(numkit_exe.as_ref()));
                    guikit::TestDriver drv1({1440.0f, 860.0f});
                    drv1.Mount([&](guikit::Context& ui) { app1.render(ui); });
                    CHECK(pumpUntil(drv1, app1, [&]() {
                        return app1.session().isConnected() && app1.session().cwdRevision() >= 1u;
                    }));

                    keel::discard(app1.session().setCwd(sub_cwd.as_ref()));
                    CHECK(pumpUntil(drv1, app1, [&]() {
                        return keel::fs_same_file(app1.session().cwd(), sub_cwd.as_ref());
                    }));

                    // Open 3 disk files + 1 untitled tab, close default Untitled1.m
                    CHECK(app1.editorPanel().openFile(file_a.as_ref()));
                    CHECK(app1.editorPanel().openFile(file_b.as_ref()));
                    CHECK(app1.editorPanel().openFile(file_vanish.as_ref()));
                    app1.editorPanel().closeDocument(0u); // close initial Untitled1.m
                    app1.editorPanel().newUntitled("% scratch untitled\nx = 1;\n");
                    drv1.Settle(2u);

                    const auto docs1 = app1.editorPanel().documents();
                    CHECK(docs1.size() == 4u);
                    doc_a_id = docs1[0u]->dock_id.clone();
                    doc_b_id = docs1[1u]->dock_id.clone();
                    docs1[1u]->breakpoints.push_back(2u);
                    docs1[1u]->breakpoints.push_back(4u);
                    docs1[1u]->controller.NavigateTo(3u, 3u);
                    app1.editorPanel().setActiveIndex(1); // beta.m active

                    // Split beta.m side-by-side to the right of alpha.m (ratio 0.42) & resize root split to 0.31 & close Figures panel
                    CHECK(app1.dockLayout().DockPanel(doc_b_id.as_ref(), guikit::DockSide::Right, doc_a_id.as_ref(), 0.42f));
                    const keel::u32 root_idx1 = app1.dockLayout().RootIndex();
                    CHECK(app1.dockLayout().SetSplitRatio(root_idx1, 0.31f));
                    CHECK(app1.dockLayout().ClosePanel("figures"));

                    // Zooming one editor tab (beta.m) MUST synchronize across all open editor tabs (incl. split alpha.m),
                    // while Command Window Console keeps its own independent zoom!
                    docs1[1u]->controller.SetZoom(1.30f);
                    drv1.Settle(3u);
                    CHECK(keel::abs(app1.editorPanel().editorZoom() - 1.30f) < 0.01f);
                    CHECK(keel::abs(docs1[0u]->controller.Zoom() - 1.30f) < 0.01f);
                    CHECK(keel::abs(docs1[1u]->controller.Zoom() - 1.30f) < 0.01f);
                    CHECK(keel::abs(app1.terminalPanel().terminalZoom() - 1.00f) < 0.01f);

                    app1.terminalPanel().setTerminalZoom(1.45f);
                    drv1.Settle(2u);
                    CHECK(keel::abs(app1.terminalPanel().terminalZoom() - 1.45f) < 0.01f);
                    CHECK(keel::abs(app1.editorPanel().editorZoom() - 1.30f) < 0.01f);

                    app1.setThemePreset(guikit::ThemePreset::Nord);
                    app1.setSyntaxPreset(guikit::SyntaxPreset::MatlabClassic);
                    app1.setUiScale(1.50f);
                    app1.setWorkspaceMode(IdeSurfaceMode::SeparateWindow);
                    app1.editorPanel().setStopOnError(true);
                    app1.workspaceModal().view().setCopySettings({
                        MatrixCopyFormat::Code,
                        MatrixCopyPrecisionMode::Custom,
                        3
                    });
                    const keel::u32 saved_stats_mask =
                        keel::to_underlying(StatBarFlag::Min) |
                        keel::to_underlying(StatBarFlag::Median) |
                        keel::to_underlying(StatBarFlag::Std);
                    app1.workspaceModal().view().setStatsSettings({true, saved_stats_mask});
                    drv1.Settle(2u);

                    IdeSessionState snap = app1.captureSessionState(nullptr);
                    snap.window_width = 1680;
                    snap.window_height = 980;
                    snap.window_maximized = true;
                    snap.show_figures = false;
                    CHECK(saveIdeSessionToFile(session_json.as_ref(), snap));
                    app1.setSessionFilePath({}); // prevent destructor from overwriting synthetic 1680x980 window geometry
                    app1.session().stop();
                }

                // Delete `vanish.m` before restarting IDE to verify resilient pruning without breaking dock splits!
                keel::discard(keel::fs_remove(file_vanish.as_ref()));

                {
                    IdeSessionState disk_loaded{};
                    CHECK(loadIdeSessionFromFile(session_json.as_ref(), disk_loaded));
                    CHECK(disk_loaded.window_width == 1680);
                    CHECK(disk_loaded.window_height == 980);
                    CHECK(disk_loaded.window_maximized);

                    IdeApp app2;
                    CHECK(app2.enableSessionPersistence(session_json.as_ref()));
                    CHECK(app2.themePreset() == guikit::ThemePreset::Nord);
                    CHECK(app2.syntaxPreset() == guikit::SyntaxPreset::MatlabClassic);
                    CHECK(keel::abs(app2.uiScale() - 1.50f) < 0.001f);
                    CHECK(keel::abs(app2.editorPanel().editorZoom() - 1.30f) < 0.01f);
                    CHECK(keel::abs(app2.terminalPanel().terminalZoom() - 1.45f) < 0.01f);
                    CHECK(app2.workspaceMode() == IdeSurfaceMode::SeparateWindow);
                    CHECK(app2.editorPanel().stopOnError());
                    CHECK(app2.workspaceModal().view().copySettings().format == MatrixCopyFormat::Code);
                    CHECK(app2.workspaceModal().view().copySettings().precision_mode == MatrixCopyPrecisionMode::Custom);
                    CHECK(app2.workspaceModal().view().copySettings().custom_precision == 3);
                    CHECK(app2.workspaceModal().view().statsSettings().visible);
                    CHECK(app2.workspaceModal().view().statsSettings().mask ==
                          (keel::to_underlying(StatBarFlag::Min) |
                           keel::to_underlying(StatBarFlag::Median) |
                           keel::to_underlying(StatBarFlag::Std)));
                    CHECK(keel::fs_same_file(app2.session().cwd(), sub_cwd.as_ref()));

                    // Only alpha.m and beta.m exist -> restored without boilerplate Untitled1.m or deleted vanish.m!
                    const auto docs2 = app2.editorPanel().documents();
                    CHECK(docs2.size() == 2u);
                    if (docs2.size() == 2u) {
                        CHECK(keel::fs_same_file(docs2[0u]->file_path.as_ref(), file_a.as_ref()));
                        CHECK(keel::fs_same_file(docs2[1u]->file_path.as_ref(), file_b.as_ref()));
                        CHECK(docs2[0u]->dock_id == doc_a_id);
                        CHECK(docs2[1u]->dock_id == doc_b_id);
                        CHECK(docs2[1u]->breakpoints.size() == 2u &&
                              docs2[1u]->breakpoints[0u] == 2u &&
                              docs2[1u]->breakpoints[1u] == 4u);
                        CHECK(keel::abs(docs2[0u]->controller.Zoom() - 1.30f) < 0.01f);
                        CHECK(keel::abs(docs2[1u]->controller.Zoom() - 1.30f) < 0.01f);
                        CHECK(docs2[1u]->cursor_line == 3u);
                    }
                    CHECK(app2.editorPanel().activeDocument() != nullptr &&
                          keel::fs_same_file(app2.editorPanel().activeDocument()->file_path.as_ref(), file_b.as_ref()));

                    // Dock layout preserved side-by-side split of alpha.m & beta.m, root 0.31 split ratio, and closed Figures!
                    const keel::u32 node_a = app2.dockLayout().FindPanelNode(doc_a_id.as_ref());
                    const keel::u32 node_b = app2.dockLayout().FindPanelNode(doc_b_id.as_ref());
                    CHECK(node_a != guikit::kDockInvalidNode && node_b != guikit::kDockInvalidNode);
                    CHECK(node_a != node_b);
                    CHECK(!app2.dockLayout().HasPanel("figures"));
                    const keel::u32 root_idx2 = app2.dockLayout().RootIndex();
                    CHECK(root_idx2 < app2.dockLayout().Nodes().size());
                    if (root_idx2 < app2.dockLayout().Nodes().size()) {
                        CHECK(keel::abs(app2.dockLayout().Nodes()[root_idx2].ratio - 0.31f) < 0.01f);
                    }

                    // Start live engine on app2 -> engine immediately adopts restored `sub_cwd`!
                    CHECK(app2.startEngine(numkit_exe.as_ref()));
                    guikit::TestDriver drv2({1680.0f, 980.0f});
                    drv2.Mount([&](guikit::Context& ui) { app2.render(ui); });
                    CHECK(pumpUntil(drv2, app2, [&]() {
                        return app2.session().isConnected() &&
                               keel::fs_same_file(app2.session().cwd(), sub_cwd.as_ref());
                    }));
                    CHECK(drv2.GetContext().GetTheme().preset == guikit::ThemePreset::Nord);
                    CHECK(drv2.GetContext().GetTheme().syntaxPreset == guikit::SyntaxPreset::MatlabClassic);

                    // Toggling scrollbar mode & terminal auto-execute paste triggers debounced auto-save
                    app2.setEditorScrollbarMode(guikit::EditorScrollbarMode::Standard);
                    drv2.StepFrame();
                    drv2.GetContext().AdvanceTime(0.50);
                    drv2.StepFrame();
                    {
                        IdeSessionState debounced1{};
                        CHECK(loadIdeSessionFromFile(session_json.as_ref(), debounced1));
                        CHECK(debounced1.editor_scrollbar_mode == guikit::EditorScrollbarMode::Standard);
                        IdeApp app3;
                        CHECK(app3.editorScrollbarMode() == guikit::EditorScrollbarMode::Minimap);
                        app3.applySessionState(debounced1);
                        CHECK(app3.editorScrollbarMode() == guikit::EditorScrollbarMode::Standard);
                    }
                    app2.terminalPanel().setAutoExecuteOnPaste(true);
                    drv2.StepFrame();
                    drv2.GetContext().AdvanceTime(0.50);
                    drv2.StepFrame();
                    {
                        IdeSessionState debounced2{};
                        CHECK(loadIdeSessionFromFile(session_json.as_ref(), debounced2));
                        CHECK(debounced2.terminal_auto_execute_paste);
                    }

                    // Mutate theme right before exit (without waiting 0.4s debounce) -> ~IdeApp() flushes atomically!
                    app2.setThemePreset(guikit::ThemePreset::Pulse);
                }

                IdeSessionState flushed_on_exit{};
                CHECK(loadIdeSessionFromFile(session_json.as_ref(), flushed_on_exit));
                CHECK(flushed_on_exit.theme_preset == guikit::ThemePreset::Pulse);
                CHECK(flushed_on_exit.syntax_preset == guikit::SyntaxPreset::MatlabClassic);
                CHECK(flushed_on_exit.open_files.size() == 2u);

                keel::discard(keel::fs_remove_all(sess_root.as_ref()));
            }
        }

        // ── Scenario 12: AddressBar (WorkingDirBar + Inspector Hierarchy Toolbar + History) ─
        {
            // 12a. parseInspectExpressionPath unit checks
            InspectRoot parsed_root;
            keel::Array<InspectStep> parsed_path;
            CHECK(parseInspectExpressionPath("V", parsed_root, parsed_path));
            CHECK(parsed_root.isWorkspaceVar() && parsed_root.target == "V" && parsed_path.empty());

            CHECK(parseInspectExpressionPath(" s.arr(2).mat ", parsed_root, parsed_path));
            CHECK(parsed_root.isWorkspaceVar() && parsed_root.target == "s" && parsed_path.size() == 3u);
            if (parsed_path.size() == 3u) {
                CHECK(parsed_path[0u].kind == StepKind::Field && parsed_path[0u].field_name == "arr");
                CHECK(parsed_path[1u].kind == StepKind::StructElem && parsed_path[1u].index == 1u);
                CHECK(parsed_path[2u].kind == StepKind::Field && parsed_path[2u].field_name == "mat");
            }
            CHECK(formatInspectTargetTitle(parsed_root, parsed_path.as_ref()) == "s.arr(2).mat");

            CHECK(parseInspectExpressionPath("c{3}.x", parsed_root, parsed_path));
            CHECK(parsed_root.isWorkspaceVar() && parsed_root.target == "c" && parsed_path.size() == 2u);
            if (parsed_path.size() == 2u) {
                CHECK(parsed_path[0u].kind == StepKind::CellElem && parsed_path[0u].index == 2u);
                CHECK(parsed_path[1u].kind == StepKind::Field && parsed_path[1u].field_name == "x");
            }

            CHECK(!parseInspectExpressionPath("", parsed_root, parsed_path));
            CHECK(!parseInspectExpressionPath("s(0)", parsed_root, parsed_path));
            CHECK(!parseInspectExpressionPath("s.", parsed_root, parsed_path));
            CHECK(!parseInspectExpressionPath("s(1", parsed_root, parsed_path));
            CHECK(!parseInspectExpressionPath("123", parsed_root, parsed_path));

            // 12b. NavigationHistory unit checks (Back/Forward + MRU deduplication)
            guikit::NavigationHistory hist;
            CHECK(!hist.CanGoBack() && !hist.CanGoForward());
            hist.Visit("A");
            hist.Visit("B");
            hist.Visit("C");
            CHECK(hist.CanGoBack() && !hist.CanGoForward());
            CHECK(hist.Recent().size() == 3u && hist.Recent()[0u] == "C" && hist.Recent()[2u] == "A");
            CHECK(hist.GoBack() == "B");
            CHECK(hist.CanGoBack() && hist.CanGoForward());
            CHECK(hist.GoForward() == "C");
            CHECK(hist.GoBack() == "B");
            hist.Visit("D"); // truncates forward C
            CHECK(!hist.CanGoForward());
            CHECK(hist.Recent().size() == 4u && hist.Recent()[0u] == "D");

            // 12c. IdeSessionState JSON round-trip of recent_working_dirs
            IdeSessionState dir_st{};
            dir_st.recent_working_dirs.push_back(keel::String::from("C:/Work/Alpha"));
            dir_st.recent_working_dirs.push_back(keel::String::from("C:/Work/Beta"));
            const keel::String dir_json = serializeIdeSessionJson(dir_st);
            IdeSessionState dir_parsed{};
            CHECK(parseIdeSessionJson(dir_json.as_ref(), dir_parsed));
            CHECK(dir_parsed.recent_working_dirs.size() == 2u);
            if (dir_parsed.recent_working_dirs.size() == 2u) {
                CHECK(dir_parsed.recent_working_dirs[0u] == "C:/Work/Alpha");
                CHECK(dir_parsed.recent_working_dirs[1u] == "C:/Work/Beta");
            }

            // 12d. Live WorkingDirBar AddressBar: `>` subfolder dropdown + Back/Forward
            const keel::String saved_cwd = keel::String::from(app.session().cwd());
            auto tmp_nav = keel::fs_create_temp_dir("nk_nav_");
            CHECK(tmp_nav.is_ok());
            if (tmp_nav.is_ok()) {
                const keel::String nav_root = keel::path_normalize(tmp_nav.value().as_ref());
                const keel::String sub_a = keel::path_join(nav_root.as_ref(), "dir_alpha");
                const keel::String sub_b = keel::path_join(nav_root.as_ref(), "dir_beta");
                CHECK(keel::fs_create_dirs(sub_a.as_ref()).is_ok());
                CHECK(keel::fs_create_dirs(sub_b.as_ref()).is_ok());

                keel::discard(app.session().setCwd(sub_a.as_ref()));
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::fs_same_file(app.session().cwd(), sub_a.as_ref()) &&
                           drv.Exists("dir_alpha");
                }));

                // Click `>` chevron between parent folder name and `dir_alpha` -> pick `dir_beta`
                const keel::StringRef root_base = keel::path_basename(nav_root.as_ref());
                const guikit::Rect parent_r = drv.GetBounds(root_base);
                const guikit::Rect alpha_r = drv.GetBounds("dir_alpha");
                CHECK(parent_r.w > 1.0f && alpha_r.w > 1.0f && alpha_r.x > parent_r.Right());
                drv.Click({(parent_r.Right() + alpha_r.x) * 0.5f, alpha_r.Center().y});
                drv.Settle(2u);
                CHECK(drv.Exists("dir_beta"));
                CHECK(drv.Click("dir_beta"));
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::fs_same_file(app.session().cwd(), sub_b.as_ref()) &&
                           drv.Exists("dir_beta");
                }));

                // WorkingDirBar Back/Forward state & MRU history populated
                CHECK(app.toolbar().workingDirBar().canGoBack());
                const auto recent_dirs = app.toolbar().workingDirBar().recentDirectories();
                CHECK(recent_dirs.size() >= 2u);

                // Click Back button in WorkingDirBar -> returns to `dir_alpha`
                const guikit::Rect back_btn_r = drv.GetBounds(app.toolbar().workingDirBar().backButtonId());
                const guikit::Rect fwd_btn_r = drv.GetBounds(app.toolbar().workingDirBar().forwardButtonId());
                CHECK(back_btn_r.w > 1.0f && fwd_btn_r.w > 1.0f);

                drv.Click(back_btn_r.Center());
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::fs_same_file(app.session().cwd(), sub_a.as_ref());
                }));
                CHECK(app.toolbar().workingDirBar().canGoForward());

                // Click Forward button -> returns to `dir_beta`
                drv.Click(fwd_btn_r.Center());
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::fs_same_file(app.session().cwd(), sub_b.as_ref());
                }));

                // WorkingDirBar manual typing autocomplete: type `<nav_root>/dir_al`, Down + Enter -> jumps to `dir_alpha`
                const guikit::Rect cur_beta_r = drv.GetBounds("dir_beta");
                const guikit::Rect browse_r = drv.GetBounds(app.toolbar().workingDirBar().browseButtonId());
                const keel::f32 trailing_left = cur_beta_r.Right() + 6.0f;
                const keel::f32 trailing_right = browse_r.x - 28.0f;
                CHECK(browse_r.w > 1.0f && trailing_right > trailing_left + 4.0f);
                drv.Click({(trailing_left + trailing_right) * 0.5f, cur_beta_r.Center().y});
                drv.Settle(2u);
                const keel::String partial_alpha = keel::format("{}/dir_al", nav_root);
                drv.TypeText(partial_alpha.as_ref());
                drv.Settle(2u);
                CHECK(drv.ContainsText("dir_alpha"));
                drv.PressKey(guikit::Key::Down);
                drv.PressKey(guikit::Key::Enter);
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::fs_same_file(app.session().cwd(), sub_a.as_ref());
                }));

                keel::String restore_cwd = (!saved_cwd.empty() && keel::fs_is_dir(saved_cwd.as_ref()))
                    ? saved_cwd.clone()
                    : keel::String{};
                if (restore_cwd.empty()) {
                    if (auto cur = keel::fs_current_dir(); cur.is_ok()) {
                        restore_cwd = keel::path_normalize(cur.value().as_ref());
                    }
                }
                if (!restore_cwd.empty()) {
                    keel::discard(app.session().setCwd(restore_cwd.as_ref()));
                    CHECK(pumpUntil(drv, app, [&]() {
                        return keel::fs_same_file(app.session().cwd(), restore_cwd.as_ref());
                    }));
                }
                keel::discard(keel::fs_remove_all(nav_root.as_ref()));
            }

            // 12e. Live Inspector Unified Workspace AddressBar: Workspace root menu, `>` field dropdown, inline path edit, Back/Forward
            keel::discard(app.session().eval(
                "a_nav = [7 8; 9 10]; b_nav.meta = 42; b_nav.arr(1).mat = [1 2; 3 4]; b_nav.arr(2).mat = [101 102 103; 104 105 106; 107 108 109];",
                true
            ));
            CHECK(pumpUntil(drv, app, [&]() {
                const auto ws = app.session().workspace();
                bool has_a = false;
                bool has_b = false;
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "a_nav") has_a = true;
                    if (ws[i].name == "b_nav") has_b = true;
                }
                return has_a && has_b;
            }));

            app.workspaceModal().openVariable("b_nav");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->path.empty() &&
                       doc->inspect_data.node_kind == InspectNodeKind::StructScalar;
            }));
            // No duplicate "Variable:" combo and no empty matrix tools toolbar for struct!
            CHECK(!drv.ContainsText("Variable:"));
            CHECK(!drv.Exists("NOTATION"));

            // Find Inspector AddressBar row (`Workspace > b_nav`) below Inspector modal HeaderBar ("Inspector — b_nav")
            const guikit::Rect insp_title_r = drv.GetBounds("Inspector \xE2\x80\x94 b_nav");
            CHECK(insp_title_r.w > 1.0f);
            guikit::Rect ws_seg_r{};
            const keel::usize ws_hits = drv.CountText("Workspace");
            for (keel::usize i = 0u; i < ws_hits; ++i) {
                const guikit::Rect cand = drv.GetBounds("Workspace", i);
                if (cand.y > insp_title_r.Bottom() && cand.y < insp_title_r.Bottom() + 44.0f) {
                    ws_seg_r = cand;
                    break;
                }
            }
            CHECK(ws_seg_r.w > 1.0f);

            auto findPopupItem = [&](keel::StringRef name) -> guikit::Rect {
                const keel::usize cnt = drv.CountText(name);
                for (keel::usize i = cnt; i > 0u; --i) {
                    const guikit::Rect cand = drv.GetBounds(name, i - 1u);
                    if (cand.y > ws_seg_r.Bottom() &&
                        cand.x >= ws_seg_r.x - 16.0f &&
                        cand.x < ws_seg_r.x + 280.0f) {
                        return cand;
                    }
                }
                return {};
            };

            // Clicking `>` chevron right of `Workspace` opens the workspace variable list -> pick `a_nav` from overlay popup!
            drv.Click({ws_seg_r.Right() + 10.0f, ws_seg_r.Center().y});
            drv.Settle(2u);
            const guikit::Rect a_nav_pop_r = findPopupItem("a_nav");
            CHECK(a_nav_pop_r.w > 1.0f);
            drv.Click(a_nav_pop_r.Center());
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "a_nav" &&
                       doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar &&
                       drv.Exists("7.0000") && drv.Exists("NOTATION");
            }));

            // Click `>` chevron right of `Workspace` again -> switch back to `b_nav` from overlay popup
            drv.Click({ws_seg_r.Right() + 10.0f, ws_seg_r.Center().y});
            drv.Settle(2u);
            const guikit::Rect b_nav_pop_r = findPopupItem("b_nav");
            CHECK(b_nav_pop_r.w > 1.0f);
            drv.Click(b_nav_pop_r.Center());
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "b_nav" &&
                       doc->inspect_data.node_kind == InspectNodeKind::StructScalar;
            }));

            // Click trailing `>` chevron right of `b_nav` segment -> pick `.arr`
            guikit::Rect s_seg_r{};
            const keel::usize s_hits = drv.CountText("b_nav");
            for (keel::usize i = 0u; i < s_hits; ++i) {
                const guikit::Rect cand = drv.GetBounds("b_nav", i);
                if (keel::abs(cand.Center().y - ws_seg_r.Center().y) < 12.0f && cand.x > ws_seg_r.Right()) {
                    s_seg_r = cand;
                    break;
                }
            }
            CHECK(s_seg_r.w > 1.0f);
            drv.Click({s_seg_r.Right() + 10.0f, s_seg_r.Center().y});
            drv.Settle(2u);
            CHECK(drv.Exists(".arr"));
            CHECK(drv.Click(".arr"));
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->path.size() == 1u &&
                       doc->path[0u].kind == StepKind::Field && doc->path[0u].field_name == "arr" &&
                       doc->inspect_data.node_kind == InspectNodeKind::StructArray;
            }));

            // Click empty trailing area of Inspector AddressBar -> type `b_nav.arr(2).mat` + Enter
            drv.Click({s_seg_r.Right() + 180.0f, s_seg_r.Center().y});
            drv.Settle(2u);
            drv.TypeText("b_nav.arr(2).mat");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->path.size() == 3u &&
                       doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar &&
                       drv.Exists("101.0000");
            }));
            CHECK(app.workspaceModal().view().canHistoryBack());

            // Click Back button in Inspector nav bar (left of `Workspace`) -> returns to `b_nav.arr`
            const keel::f32 insp_btn_h = drv.GetContext().GetTheme().GetMetrics(guikit::UiSize::Sm).defaultHeight;
            const keel::f32 insp_bar_left = ws_seg_r.x - 13.0f; // paddingX (8) + segPadX (5)
            const keel::f32 insp_up_cx = insp_bar_left - 4.0f - insp_btn_h * 0.5f;
            const keel::f32 insp_fwd_cx = insp_up_cx - 4.0f - insp_btn_h;
            const keel::f32 insp_back_cx = insp_fwd_cx - 4.0f - insp_btn_h;
            drv.Click({insp_back_cx, ws_seg_r.Center().y});
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->path.size() == 1u &&
                       doc->inspect_data.node_kind == InspectNodeKind::StructArray;
            }));

            // Direct deep open (fresh InspectorDocument) auto-prefetches ancestor depth caches (`0..2`)
            app.workspaceModal().close();
            drv.Settle(2u);
            InspectStep direct_path[3];
            direct_path[0u].kind = StepKind::Field;
            direct_path[0u].field_name = keel::String::from("arr");
            direct_path[1u].kind = StepKind::StructElem;
            direct_path[1u].index = 1u;
            direct_path[2u].kind = StepKind::Field;
            direct_path[2u].field_name = keel::String::from("mat");
            app.workspaceModal().openVariable("b_nav", keel::ArrayRef<InspectStep>(direct_path, 3u));
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->path.size() == 3u &&
                       doc->depth_cache.size() >= 3u &&
                       !doc->depth_cache[0u].children.empty() &&
                       !doc->depth_cache[1u].children.empty() &&
                       !doc->depth_cache[2u].children.empty();
            }));

            // Async Inspector AddressBar autocomplete: open `a_nav`, type `b_nav.ar` -> wait for async popup ->
            // Tab expands `b_nav.arr(` -> Down x2 + Enter jumps straight to `b_nav.arr(2)`!
            app.workspaceModal().openVariable("a_nav");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "a_nav";
            }));
            drv.Click({s_seg_r.Right() + 180.0f, ws_seg_r.Center().y});
            drv.Settle(2u);
            drv.TypeText("b_nav.ar");
            CHECK(pumpUntil(drv, app, [&]() {
                return drv.Exists("b_nav.arr");
            }));
            drv.PressKey(guikit::Key::Tab);
            CHECK(pumpUntil(drv, app, [&]() {
                return drv.Exists("b_nav.arr(1)") && drv.Exists("b_nav.arr(2)");
            }));
            drv.PressKey(guikit::Key::Down);
            drv.PressKey(guikit::Key::Down);
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "b_nav" &&
                       doc->path.size() == 2u &&
                       doc->path[1u].kind == StepKind::StructElem && doc->path[1u].index == 1u &&
                       doc->inspect_data.node_kind == InspectNodeKind::StructScalar;
            }));
            app.workspaceModal().close();
            drv.Settle(2u);
        }

        // ── Scenario 13: Unified Inspector Toolbar, Cell Grid/List Toggle, Character Column Width & Auto-Fit ─
        {
            // 13a. IdeSessionState JSON round-trip & clamping for `inspectorColumnWidths`,
            // `workspaceColumns`, and `inspectorListColumns`
            IdeSessionState cw_st{};
            CHECK(cw_st.inspector_col_widths.numeric_chars == kDefaultNumericColChars);
            CHECK(cw_st.inspector_col_widths.cell_chars == kDefaultCellColChars);
            CHECK(cw_st.inspector_cell_view_mode == InspectorCellViewMode::Grid);
            CHECK(cw_st.workspace_columns_mask == kDefaultWorkspaceColMask);
            CHECK(cw_st.inspector_list_columns_mask == kDefaultInspectorListColMask);
            cw_st.inspector_col_widths.numeric_chars = 14;
            cw_st.inspector_col_widths.cell_chars = 24;
            cw_st.inspector_cell_view_mode = InspectorCellViewMode::List;
            cw_st.workspace_columns_mask =
                keel::to_underlying(VarTableColFlag::Value) |
                keel::to_underlying(VarTableColFlag::Bytes) |
                keel::to_underlying(VarTableColFlag::Std);
            cw_st.inspector_list_columns_mask =
                keel::to_underlying(VarTableColFlag::Value) |
                keel::to_underlying(VarTableColFlag::Class) |
                keel::to_underlying(VarTableColFlag::Min) |
                keel::to_underlying(VarTableColFlag::Count);
            const keel::String cw_json = serializeIdeSessionJson(cw_st);
            IdeSessionState cw_parsed{};
            CHECK(parseIdeSessionJson(cw_json.as_ref(), cw_parsed));
            CHECK(cw_parsed.inspector_col_widths.numeric_chars == 14);
            CHECK(cw_parsed.inspector_col_widths.cell_chars == 24);
            CHECK(cw_parsed.inspector_cell_view_mode == InspectorCellViewMode::List);
            CHECK(cw_parsed.workspace_columns_mask == cw_st.workspace_columns_mask);
            CHECK(cw_parsed.inspector_list_columns_mask == cw_st.inspector_list_columns_mask);

            // Clamping out-of-range values & empty column arrays
            IdeSessionState cw_clamped{};
            CHECK(parseIdeSessionJson(
                "{\"inspectorColumnWidths\":{\"numericChars\":1,\"cellChars\":999},"
                "\"workspaceColumns\":[],\"inspectorListColumns\":[]}",
                cw_clamped
            ));
            CHECK(cw_clamped.inspector_col_widths.numeric_chars == kMinInspectorColChars);
            CHECK(cw_clamped.inspector_col_widths.cell_chars == kMaxInspectorColChars);
            CHECK(cw_clamped.workspace_columns_mask == 0u);
            CHECK(cw_clamped.inspector_list_columns_mask == 0u);

            // 13b. Live CellArray unified toolbar (`Grid | List`, `WIDTH` in chars, `Fit`, no legacy hint row)
            keel::discard(app.session().eval(
                "c_tb = {1, ones(12, 34); 'short', 'a_very_long_cell_preview_string_for_autofit'}; "
                "m_tb = [1.25 123456.789; 2.5 987654.321];",
                true
            ));
            CHECK(pumpUntil(drv, app, [&]() {
                const auto ws = app.session().workspace();
                bool has_c = false;
                bool has_m = false;
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "c_tb") has_c = true;
                    if (ws[i].name == "m_tb") has_m = true;
                }
                return has_c && has_m;
            }));

            app.workspaceModal().view().setColumnWidthSettings({kDefaultNumericColChars, kDefaultCellColChars});
            app.workspaceModal().openVariable("c_tb");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "c_tb" &&
                       doc->inspect_data.node_kind == InspectNodeKind::CellArray &&
                       drv.Exists("Grid") && drv.Exists("List") &&
                       drv.Exists("Fit") && drv.ContainsText("a_very_long");
            }));
            // Legacy separate hint row is gone, and `Grid` + `Fit` live on the exact same toolbar row
            CHECK(!drv.ContainsText("Double-click any cell"));
            const guikit::Rect grid_btn_r = drv.GetBounds("Grid");
            const guikit::Rect fit_btn_r = drv.GetBounds("Fit");
            CHECK(grid_btn_r.w > 1.0f && fit_btn_r.w > 1.0f);
            CHECK(keel::abs(grid_btn_r.Center().y - fit_btn_r.Center().y) < 6.0f);

            // Default cell column width matches `kDefaultCellColChars` (18 chars -> ~146px),
            // and in `Grid` mode NO child statistics are computed on the engine!
            keel::f32 default_cell_px = 0.0f;
            {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                CHECK(doc != nullptr);
                if (doc != nullptr) {
                    default_cell_px = doc->matrix_view.columnWidthFor(0u);
                    CHECK(default_cell_px >= 120.0f && default_cell_px <= 220.0f);
                    CHECK(keel::abs(doc->matrix_view.columnWidthFor(1u) - default_cell_px) < 0.5f);
                    CHECK(doc->synced_child_stats_scope == VarStatsScope::None);
                    if (!doc->inspect_data.children.empty()) {
                        CHECK(!doc->inspect_data.children[0u].stats.has_basic);
                    }
                }
            }

            // Clicking `Fit` auto-fits col 0 (short) and col 1 (long) individually WITHOUT modifying saved `cell_chars`!
            CHECK(drv.Click("Fit"));
            drv.Settle(2u);
            {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                CHECK(doc != nullptr);
                if (doc != nullptr) {
                    const keel::f32 w0 = doc->matrix_view.columnWidthFor(0u);
                    const keel::f32 w1 = doc->matrix_view.columnWidthFor(1u);
                    CHECK(w1 > w0 + 40.0f);
                    CHECK(w1 > default_cell_px);
                }
                CHECK(app.workspaceModal().view().columnWidthSettings().cell_chars == kDefaultCellColChars);
                CHECK(app.workspaceModal().view().columnWidthSettings().numeric_chars == kDefaultNumericColChars);
            }

            // Switch to `List` via toolbar segmented control -> shows Element List columns, hides `Fit` and info badge.
            // With default list columns (`Value|Size|Bytes|Class`, no stats checked), child stats remain uncomputed!
            CHECK(drv.Click("List"));
            drv.Settle(2u);
            CHECK(drv.Exists("Index") && drv.Exists("Class") && drv.Exists("Bytes") && !drv.Exists("Fit"));
            {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                CHECK(doc != nullptr && doc->inspect_data.children.size() == 4u);
                if (doc != nullptr && doc->inspect_data.children.size() == 4u) {
                    CHECK(doc->synced_child_stats_scope == VarStatsScope::None);
                    CHECK(!doc->inspect_data.children[0u].stats.has_basic);
                }
            }
            // Verify no `2x2 cell` badge exists on the inspector toolbar row
            {
                bool badge_in_toolbar = false;
                const keel::usize n_cell_txt = drv.CountText("2x2 cell");
                for (keel::usize ti = 0u; ti < n_cell_txt; ++ti) {
                    const guikit::Rect r = drv.GetBounds("2x2 cell", ti);
                    if (keel::abs(r.Center().y - grid_btn_r.Center().y) < 12.0f) {
                        badge_in_toolbar = true;
                    }
                }
                CHECK(!badge_in_toolbar);
            }

            // Toolbar in `Cell (List)` exposes `Columns`, toggleable `Statistics` SplitButton, and `Sort: Index`,
            // and `Value` uses a compact fixed width (not flex-stretched across the whole dialog)
            CHECK(drv.Exists("Columns") && drv.Exists("Statistics") && drv.Exists("Sort: Index"));
            {
                const guikit::Rect idx_hdr_r = drv.GetBounds("Index");
                guikit::Rect val_hdr_r{};
                guikit::Rect size_hdr_r{};
                const keel::usize vc = drv.CountText("Value");
                for (keel::usize i = 0u; i < vc; ++i) {
                    const guikit::Rect r = drv.GetBounds("Value", i);
                    if (keel::abs(r.Center().y - idx_hdr_r.Center().y) < 8.0f && r.x > idx_hdr_r.x) {
                        val_hdr_r = r;
                        break;
                    }
                }
                const keel::usize sc = drv.CountText("Size");
                for (keel::usize i = 0u; i < sc; ++i) {
                    const guikit::Rect r = drv.GetBounds("Size", i);
                    if (keel::abs(r.Center().y - idx_hdr_r.Center().y) < 8.0f && r.x > idx_hdr_r.x) {
                        size_hdr_r = r;
                        break;
                    }
                }
                CHECK(val_hdr_r.w > 1.0f && size_hdr_r.w > 1.0f);
                CHECK((size_hdr_r.x - val_hdr_r.x) < 280.0f);
            }
            {
                const guikit::Rect tb_stats_r = drv.GetBounds("Statistics");
                CHECK(tb_stats_r.w > 1.0f && keel::abs(tb_stats_r.Center().y - grid_btn_r.Center().y) < 6.0f);
                // Click left body of `Statistics` SplitButton -> toggles default stats ON (BasicOnly lazy fetch!)
                drv.Click(tb_stats_r.Center());
                CHECK(pumpUntil(drv, app, [&]() {
                    const InspectorDocument* doc = app.workspaceModal().activeDocument();
                    return doc && doc->synced_child_stats_scope == VarStatsScope::BasicOnly &&
                           (app.workspaceModal().view().listColumnsMask() & kVarTableStatsColMask) != 0u &&
                           doc->inspect_data.children.size() == 4u &&
                           doc->inspect_data.children[0u].stats.has_basic &&
                           !doc->inspect_data.children[2u].stats.has_order;
                }));
                // Sort by `Max` (visible stat column) -> then toggle Statistics OFF -> sort automatically resets to `Sort: Index`!
                const guikit::Rect max_hdr_r = drv.GetBounds("Max");
                CHECK(max_hdr_r.w > 1.0f);
                drv.Click(max_hdr_r.Center());
                drv.Settle(2u);
                CHECK(drv.Exists("Sort: Max"));
                // Click Statistics toggle again -> turns stats OFF and resets hidden sort column back to `Index`
                drv.Click(tb_stats_r.Center());
                drv.Settle(2u);
                CHECK((app.workspaceModal().view().listColumnsMask() & kVarTableStatsColMask) == 0u);
                CHECK(drv.Exists("Sort: Index"));

                // Picking a hidden column in `Sort: Index` (`Statistics -> Median`) auto-enables it and keeps sort active!
                CHECK(drv.Click("Sort: Index"));
                drv.Settle(2u);
                {
                    guikit::Rect sort_stats_r{};
                    const keel::usize sc = drv.CountText("Statistics");
                    for (keel::usize si = sc; si > 0u; --si) {
                        const guikit::Rect r = drv.GetBounds("Statistics", si - 1u);
                        if (r.y > grid_btn_r.Bottom()) {
                            sort_stats_r = r;
                            break;
                        }
                    }
                    CHECK(sort_stats_r.w > 1.0f);
                    drv.MoveTo(sort_stats_r.Center());
                    drv.Settle(2u);
                }
                CHECK(drv.Click("Median"));
                CHECK(pumpUntil(drv, app, [&]() {
                    const InspectorDocument* doc = app.workspaceModal().activeDocument();
                    return doc && doc->synced_child_stats_scope == VarStatsScope::Full &&
                           (app.workspaceModal().view().listColumnsMask() & keel::to_underlying(VarTableColFlag::Median)) != 0u &&
                           drv.Exists("Sort: Median");
                }));
                // Toggle Statistics OFF again -> turns Median off and resets sort cleanly back to `Sort: Index`
                drv.Click(tb_stats_r.Center());
                drv.Settle(2u);
                CHECK((app.workspaceModal().view().listColumnsMask() & kVarTableStatsColMask) == 0u);
                CHECK(drv.Exists("Sort: Index"));
            }

            // Right-click sticky `Index` header -> open `Statistics` submenu -> verify `Select all` & `Clear all`
            // and lazy on-demand Full stats computation of CellArray children!
            const guikit::Rect cell_idx_hdr = drv.GetBounds("Index");
            CHECK(cell_idx_hdr.w > 1.0f);
            drv.RightClick(cell_idx_hdr.Center());
            drv.Settle(2u);
            CHECK(drv.Exists("Sort By") && drv.Exists("Reset Default Columns"));
            {
                guikit::Rect stats_sub_r{};
                const keel::usize sc = drv.CountText("Statistics");
                for (keel::usize si = sc; si > 0u; --si) {
                    const guikit::Rect r = drv.GetBounds("Statistics", si - 1u);
                    if (r.y > cell_idx_hdr.Bottom()) {
                        stats_sub_r = r;
                        break;
                    }
                }
                CHECK(stats_sub_r.w > 1.0f);
                drv.MoveTo(stats_sub_r.Center());
                drv.Settle(2u);
            }
            CHECK(drv.Exists("Select all") && drv.Exists("Clear all"));
            CHECK(drv.Click("Select all"));
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->synced_child_stats_scope == VarStatsScope::Full &&
                       doc->inspect_data.children.size() == 4u &&
                       doc->inspect_data.children[0u].stats.has_basic &&
                       doc->inspect_data.children[2u].stats.has_order;
            }));
            {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                CHECK(doc != nullptr && doc->inspect_data.children.size() == 4u);
                if (doc != nullptr && doc->inspect_data.children.size() == 4u) {
                    const WorkspaceVarEntry& e0 = doc->inspect_data.children[0u]; // {1,1} = 1
                    const WorkspaceVarEntry& e2 = doc->inspect_data.children[2u]; // {1,2} = ones(12,34)
                    CHECK(keel::abs(e0.stats.min_val - 1.0) < 1e-9 && keel::abs(e0.stats.max_val - 1.0) < 1e-9);
                    CHECK(e2.stats.finite_count == 408u && keel::abs(e2.stats.mean_val - 1.0) < 1e-9);
                }
                CHECK((app.workspaceModal().view().listColumnsMask() & kVarTableStatsColMask) == kVarTableStatsColMask);
            }
            CHECK(drv.Click("Clear all"));
            drv.Settle(2u);
            CHECK((app.workspaceModal().view().listColumnsMask() & kVarTableStatsColMask) == 0u);
            CHECK((app.workspaceModal().view().listColumnsMask() & keel::to_underlying(VarTableColFlag::Bytes)) != 0u);
            {
                // Click `Bytes` checkbox inside the overlay context menu (below the header row)
                guikit::Rect bytes_item{};
                const keel::usize bc = drv.CountText("Bytes");
                for (keel::usize bi = bc; bi > 0u; --bi) {
                    const guikit::Rect r = drv.GetBounds("Bytes", bi - 1u);
                    if (r.y > cell_idx_hdr.Bottom()) {
                        bytes_item = r;
                        break;
                    }
                }
                CHECK(bytes_item.w > 1.0f);
                drv.Click(bytes_item.Center());
                drv.Settle(2u);
            }
            CHECK((app.workspaceModal().view().listColumnsMask() & keel::to_underlying(VarTableColFlag::Bytes)) == 0u);
            CHECK(drv.Click("Reset Default Columns"));
            drv.Settle(2u);
            CHECK(app.workspaceModal().view().listColumnsMask() == kDefaultInspectorListColMask);

            // `Grid | List` selection persists across closing/reopening inspector and switching variables!
            CHECK(app.workspaceModal().view().cellViewMode() == InspectorCellViewMode::List);
            app.workspaceModal().close();
            drv.Settle(2u);
            app.workspaceModal().openVariable("c_tb");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "c_tb" &&
                       drv.Exists("Index") && drv.Exists("Columns") && !drv.Exists("Fit");
            }));
            CHECK(app.captureSessionState(nullptr).inspector_cell_view_mode == InspectorCellViewMode::List);

            // Switch back to `Grid` -> restores grid & `Fit`
            CHECK(drv.Click("Grid"));
            drv.Settle(2u);
            CHECK(drv.Exists("Fit"));
            CHECK(app.workspaceModal().view().cellViewMode() == InspectorCellViewMode::Grid);

            // 13c. Numeric matrix uses independent `numeric_chars` bucket, lazy stats (OFF = zero VarStatsReq), & transient `Fit`
            app.workspaceModal().view().setStatsSettings({false, kDefaultStatBarMask});
            app.workspaceModal().view().setColumnWidthSettings({14, 22});
            app.workspaceModal().openVariable("m_tb");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "m_tb" &&
                       doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar &&
                       drv.Exists("1.2500") && drv.Exists("Fit");
            }));
            {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                CHECK(doc != nullptr);
                if (doc != nullptr) {
                    const keel::f32 w0_14 = doc->matrix_view.columnWidthFor(0u);
                    CHECK(w0_14 >= 100.0f && w0_14 <= 180.0f);
                    // With stats bar OFF & heatmap OFF, NO stats request is sent!
                    CHECK(doc->matrix_view.statsFetchedScope() == VarStatsScope::None);
                }
            }
            // Clicking Σ ON triggers on-demand BasicOnly stats fetch (`min/max/mean/n`)
            CHECK(drv.Click("\xCE\xA3"));
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->matrix_view.statsFetchedScope() == VarStatsScope::BasicOnly && drv.Exists("min");
            }));
            app.workspaceModal().view().setStatsSettings({false, kDefaultStatBarMask});
            drv.Settle(2u);
            CHECK(drv.Click("Fit"));
            drv.Settle(2u);
            {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                CHECK(doc != nullptr);
                if (doc != nullptr) {
                    CHECK(doc->matrix_view.columnWidthFor(1u) > doc->matrix_view.columnWidthFor(0u));
                }
                // Persisted slider settings remain untouched by Auto-Fit!
                CHECK(app.workspaceModal().view().columnWidthSettings().numeric_chars == 14);
                CHECK(app.workspaceModal().view().columnWidthSettings().cell_chars == 22);
            }

            // 13d. StructArray unified toolbar has `[ Grid | List ]`, `#`, `Index`, `Fit`, & header RMB field toggles
            InspectStep arr_step[1];
            arr_step[0u].kind = StepKind::Field;
            arr_step[0u].field_name = keel::String::from("arr");
            app.workspaceModal().openVariable("b_nav", keel::ArrayRef<InspectStep>(arr_step, 1u));
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->inspect_data.node_kind == InspectNodeKind::StructArray &&
                       drv.Exists("Grid") && drv.Exists("List") &&
                       drv.Exists("#") && drv.Exists("Index") && drv.Exists("Fit") && drv.Exists("mat");
            }));
            CHECK(!drv.ContainsText("elems,"));
            CHECK(drv.Click("Fit"));
            drv.Settle(2u);
            CHECK(app.workspaceModal().view().columnWidthSettings().cell_chars == 22);

            // Right-click StructArray `Index` header -> uncheck `mat` field -> click `Show All Fields`
            const guikit::Rect idx_hdr = drv.GetBounds("Index");
            CHECK(idx_hdr.w > 1.0f);
            drv.RightClick(idx_hdr.Center());
            drv.Settle(2u);
            CHECK(drv.Exists("Show All Fields") && drv.Exists("Auto-Fit Columns") && drv.Exists("Reset Default Columns"));
            {
                const guikit::Rect show_all_r = drv.GetBounds("Show All Fields");
                guikit::Rect mat_item{};
                const keel::usize mc = drv.CountText("mat");
                for (keel::usize mi = mc; mi > 0u; --mi) {
                    const guikit::Rect r = drv.GetBounds("mat", mi - 1u);
                    if (r.y < show_all_r.y && keel::abs(r.x - show_all_r.x) < 48.0f) {
                        mat_item = r;
                        break;
                    }
                }
                CHECK(mat_item.w > 1.0f);
                drv.Click(mat_item.Center());
                drv.Settle(2u);
            }
            CHECK(drv.Click("Show All Fields"));
            drv.Settle(2u);
            CHECK(drv.Exists("mat"));

            // StructArray toolbar has `Fit` AND `Columns` dropdown
            CHECK(drv.Exists("Columns"));

            // StructScalar toolbar has `Columns`, `Statistics`, `Sort: Field` (no `Add Field` and no `1x1 struct` badge)
            app.workspaceModal().openVariable("b_nav");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->inspect_data.node_kind == InspectNodeKind::StructScalar &&
                       drv.Exists("Columns") && drv.Exists("Statistics") && drv.Exists("Sort: Field") &&
                       drv.Exists("Field");
            }));
            CHECK(!drv.ContainsText("Add Field"));
            CHECK(!drv.ContainsText("1x1 struct ("));
            const guikit::Rect field_hdr = drv.GetBounds("Field");
            CHECK(field_hdr.w > 1.0f);
            drv.RightClick(field_hdr.Center());
            drv.Settle(2u);
            CHECK(drv.Exists("Sort By") && drv.Exists("Reset Default Columns"));
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);

            // Capture/restore IdeSessionState preserves column widths and both Workspace & Inspector column masks cleanly.
            // Also verify Workspace lazy stats: with only `Value|Bytes` enabled, engine skips workspace stats completely!
            app.workspacePanel().setColumnsMask(
                keel::to_underlying(VarTableColFlag::Value) | keel::to_underlying(VarTableColFlag::Bytes)
            );
            app.workspaceModal().view().setListColumnsMask(
                keel::to_underlying(VarTableColFlag::Value) | keel::to_underlying(VarTableColFlag::Mean)
            );
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().workspaceStatsScope() != VarStatsScope::None) return false;
                const auto ws = app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "m_tb") {
                        return !ws[i].stats.has_basic;
                    }
                }
                return false;
            }));
            const IdeSessionState snap = app.captureSessionState(nullptr);
            CHECK(snap.inspector_col_widths.numeric_chars == 14);
            CHECK(snap.inspector_col_widths.cell_chars == 22);
            CHECK(snap.workspace_columns_mask ==
                  (keel::to_underlying(VarTableColFlag::Value) | keel::to_underlying(VarTableColFlag::Bytes)));
            CHECK(snap.inspector_list_columns_mask ==
                  (keel::to_underlying(VarTableColFlag::Value) | keel::to_underlying(VarTableColFlag::Mean)));
            app.workspacePanel().resetDefaultColumns();
            app.workspaceModal().view().setListColumnsMask(kDefaultInspectorListColMask);
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().workspaceStatsScope() != VarStatsScope::BasicOnly) return false;
                const auto ws = app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "m_tb") {
                        return ws[i].stats.has_basic && !ws[i].stats.has_order;
                    }
                }
                return false;
            }));

            app.workspaceModal().close();
            drv.Settle(2u);
        }

        // ── Test 14: Collapsible IDE DockArea Rails, Toolbar Layout Toggles & Lazy Stats Pause ──
        {
            CHECK(app.isLeftSidebarOpen());
            CHECK(app.isBottomPanelOpen());
            CHECK(app.isRightSidebarOpen());

            // 1-click Left Sidebar toggle collapses the entire left V(files, workspace) split into one merged rail
            app.toggleLeftSidebar();
            drv.Settle(4u);
            CHECK(!app.isLeftSidebarOpen());
            CHECK(app.dockLayout().IsPanelCollapsed("filesystem"));
            CHECK(app.dockLayout().IsPanelCollapsed("workspace"));
            // Collapsing Workspace pauses background workspace stats scope cleanly
            CHECK(app.session().workspaceStatsScope() == VarStatsScope::None);
            const IdeSessionState col_snap = app.captureSessionState(nullptr);
            CHECK(col_snap.dock_layout.contains("VC("));

            // 1-click Left Sidebar toggle again restores BOTH files & workspace expanded
            app.toggleLeftSidebar();
            drv.Settle(3u);
            CHECK(app.isLeftSidebarOpen());
            CHECK(!app.dockLayout().IsPanelCollapsed("filesystem"));
            CHECK(!app.dockLayout().IsPanelCollapsed("workspace"));
            CHECK(app.session().workspaceStatsScope() == VarStatsScope::BasicOnly);

            // Accordion state preservation: fold workspace down, toggle left sidebar off & on -> workspace stays folded
            CHECK(app.dockLayout().SetPanelCollapsed("workspace", true));
            drv.Settle(2u);
            CHECK(app.isLeftSidebarOpen());
            app.toggleLeftSidebar();
            drv.Settle(3u);
            CHECK(!app.isLeftSidebarOpen());
            app.toggleLeftSidebar();
            drv.Settle(3u);
            CHECK(!app.dockLayout().IsPanelCollapsed("filesystem"));
            CHECK(app.dockLayout().IsPanelCollapsed("workspace"));

            // Bottom & Right 1-click toolbar toggles
            app.toggleBottomPanel();
            app.toggleRightSidebar();
            drv.Settle(3u);
            CHECK(!app.isBottomPanelOpen());
            CHECK(!app.isRightSidebarOpen());
            app.toggleBottomPanel();
            app.toggleRightSidebar();
            drv.Settle(2u);
            CHECK(app.isBottomPanelOpen());
            CHECK(app.isRightSidebarOpen());

            // Semantic KeyAction shortcuts via closed MenuBar accelerator dispatch (Ctrl+B, Ctrl+J, Ctrl+Alt+B)
            CHECK(app.dockLayout().ExpandAllCollapsed());
            drv.Settle(2u);
            drv.PressChord(guikit::KeyChord::Primary(guikit::Key::B));
            drv.Settle(3u);
            CHECK(!app.isLeftSidebarOpen());
            drv.PressChord(guikit::KeyChord::Primary(guikit::Key::B));
            drv.Settle(3u);
            CHECK(app.isLeftSidebarOpen());
            drv.PressChord(guikit::KeyChord::Primary(guikit::Key::J));
            drv.Settle(3u);
            CHECK(!app.isBottomPanelOpen());
            drv.PressChord(guikit::KeyChord::Primary(guikit::Key::J));
            drv.Settle(3u);
            CHECK(app.isBottomPanelOpen());
            drv.PressChord(guikit::KeyChord::Primary(guikit::Key::B, false, true));
            drv.Settle(3u);
            CHECK(!app.isRightSidebarOpen());
            drv.PressChord(guikit::KeyChord::Primary(guikit::Key::B, false, true));
            drv.Settle(3u);
            CHECK(app.isRightSidebarOpen());

            // Script editor tabs have `.collapsible = false` -> auto-expand if forced via model API,
            // and toggling any sidebar while a script is maximized restores normal layout cleanly
            const auto docs = app.editorPanel().documents();
            if (!docs.empty()) {
                const keel::StringRef doc_id = docs[0u]->dock_id.as_ref();
                keel::discard(app.dockLayout().SetPanelCollapsed(doc_id, true));
                drv.Settle(2u);
                CHECK(!app.dockLayout().IsPanelCollapsed(doc_id));

                CHECK(app.dockLayout().ExpandPanel(doc_id));
                drv.Settle(2u);
                CHECK(app.dockLayout().HasExpandedPanel());
                app.toggleLeftSidebar();
                drv.Settle(3u);
                CHECK(!app.dockLayout().HasExpandedPanel());
                CHECK(!app.isLeftSidebarOpen());
                app.toggleLeftSidebar();
                drv.Settle(3u);
                CHECK(app.isLeftSidebarOpen());
            }

            keel::discard(app.dockLayout().ExpandAllCollapsed());
            drv.Settle(2u);
            CHECK(app.session().workspaceStatsScope() == VarStatsScope::BasicOnly);
        }

        // ── Test 15: Sparse Matrices (Double/Complex/Logical), CSC Tiles, Exact O(nnz) Stats,
        //             String <missing>, UTF-8 Truncation, Anonymous Handles & Object Previews ──
        {
            const keel::u64 gen_before = app.session().workspaceGeneration();
            keel::discard(app.session().eval(
                "sp_eye = speye(8); "
                "sp_mat = sparse([1,2,3,4],[1,3,2,4],[10,20,30,40],5,5); "
                "sp_cplx = sparse([1,2],[1,2],[3+4i, -5i],4,4); "
                "sp_log = sparse(eye(3) > 0); "
                "str_miss = [\"present\", string(missing), \"\"]; "
                "str_cyr_long = \"Длинная русская строка для проверки безопасной UTF-8 обрезки превью в Workspace!\"; "
                "fn_anon = @(x, y) x.^2 + y.^2; "
                "tbl_obj = table([1;2], {'A';'B'}, 'VariableNames', {'ID','Tag'}); "
                "sa_test = struct('id',{1,2,3,4},'name',{'A','B','C','D'},'data',{magic(2),eye(2),[1+1i,2-2i],0});",
                false, {}, {}, false
            ));
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() && app.session().workspaceGeneration() > gen_before;
            }));
            CHECK(app.session().lastEvalResponse().ok);
            CHECK(app.session().isConnected());

            const auto ws = app.session().workspace();
            auto findWs = [&](keel::StringRef name) -> const WorkspaceVarEntry* {
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == name) return &ws[i];
                }
                return nullptr;
            };

            const WorkspaceVarEntry* e_eye = findWs("sp_eye");
            const WorkspaceVarEntry* e_mat = findWs("sp_mat");
            const WorkspaceVarEntry* e_cplx = findWs("sp_cplx");
            const WorkspaceVarEntry* e_log = findWs("sp_log");
            const WorkspaceVarEntry* e_str = findWs("str_miss");
            const WorkspaceVarEntry* e_cyr = findWs("str_cyr_long");
            const WorkspaceVarEntry* e_fn = findWs("fn_anon");
            const WorkspaceVarEntry* e_tbl = findWs("tbl_obj");
            CHECK(e_eye != nullptr && e_mat != nullptr && e_cplx != nullptr && e_log != nullptr);
            CHECK(e_str != nullptr && e_cyr != nullptr && e_fn != nullptr && e_tbl != nullptr);
            if (e_eye != nullptr) {
                CHECK(e_eye->preview.contains("sparse double"));
                CHECK(e_eye->bytes > 0u);
                CHECK(e_eye->stats.has_basic);
                CHECK(keel::abs(e_eye->stats.min_val - 0.0) < 1e-12);
                CHECK(keel::abs(e_eye->stats.max_val - 1.0) < 1e-12);
                CHECK(keel::abs(e_eye->stats.mean_val - 0.125) < 1e-12);
                CHECK(keel::abs(e_eye->stats.var_val - (1.0 / 9.0)) < 1e-9);
                CHECK(keel::abs(e_eye->stats.std_val - (1.0 / 3.0)) < 1e-9);
            }
            if (e_mat != nullptr) {
                CHECK(e_mat->preview.contains("sparse double"));
                CHECK(e_mat->bytes > 0u);
                CHECK(e_mat->stats.has_basic);
                CHECK(keel::abs(e_mat->stats.min_val - 0.0) < 1e-12);
                CHECK(keel::abs(e_mat->stats.max_val - 40.0) < 1e-12);
                CHECK(keel::abs(e_mat->stats.mean_val - 4.0) < 1e-12);
            }
            if (e_cplx != nullptr) {
                CHECK(e_cplx->preview.contains("sparse complex double"));
                CHECK(e_cplx->bytes > 0u);
                CHECK(e_cplx->stats.has_basic);
                CHECK(keel::abs(e_cplx->stats.max_val - 5.0) < 1e-9);
            }
            if (e_log != nullptr) {
                CHECK(e_log->preview.contains("sparse logical"));
                CHECK(e_log->bytes > 0u);
                CHECK(e_log->stats.has_basic);
                CHECK(keel::abs(e_log->stats.mean_val - (1.0 / 3.0)) < 1e-9);
            }
            if (e_str != nullptr) {
                CHECK(e_str->bytes >= 7u); // "present"
            }
            if (e_cyr != nullptr) {
                CHECK(e_cyr->preview.ends_with("...\""));
            }
            if (e_fn != nullptr) {
                CHECK(e_fn->preview.contains("@("));
            }
            if (e_tbl != nullptr) {
                CHECK(e_tbl->preview.contains("table"));
            }

            // Request explicit Full stats on sp_mat: verify exact O(nnz log nnz) median & mode = 0
            VarStatsRequest sp_sreq;
            sp_sreq.root = InspectRoot::workspaceVar("sp_mat");
            sp_sreq.scope = VarStatsScope::Full;
            bool sp_stats_done = false;
            bool sp_stats_ok = false;
            VarStatsData sp_stats{};
            keel::discard(app.session().requestStats(sp_sreq, [&](keel::u32, bool ok, VarStatsResponse sr, keel::StringRef) {
                sp_stats_ok = ok;
                sp_stats = sr.stats;
                sp_stats_done = true;
            }));
            CHECK(pumpUntil(drv, app, [&]() { return sp_stats_done; }));
            CHECK(sp_stats_ok);
            CHECK(sp_stats.has_basic && sp_stats.has_order);
            CHECK(keel::abs(sp_stats.median_val - 0.0) < 1e-12);
            CHECK(keel::abs(sp_stats.mode_val - 0.0) < 1e-12);

            // Inspect sp_mat: verify CSC tile shows real nonzero values (not all zeros)
            app.workspaceModal().openVariable("sp_mat");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && drv.Exists("10.0000") && drv.Exists("40.0000");
            }));

            // Inspect str_miss: verify missing element renders as "<missing>"
            app.workspaceModal().openVariable("str_miss");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && drv.Exists("present") && drv.Exists("<missing>");
            }));

            // Inspect sa_test (1x4 struct with 3 fields):
            // 1) Breadcrumb dropdown must contain EXACTLY 4 struct elements (1)..(4), NOT 4*3=12 flattened field cells!
            // 2) Element (3).data = [1+1i, 2-2i] preview must keep imaginary parts ("complex double" + "1+1i" + "2-2i").
            // 3) List mode shows both `#` (linear) and `Index` (`(1,1)`..`(1,4)`), while Grid mode renders compact field
            //    summaries (`id=1, name='A', ...`) and persists `inspector_struct_view_mode` in IdeSessionState.
            app.workspaceModal().openVariable("sa_test");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data &&
                       doc->inspect_data.node_kind == InspectNodeKind::StructArray &&
                       !doc->depth_cache.empty() &&
                       drv.Exists("#") && drv.Exists("Index") && drv.Exists("(1,1)") && drv.Exists("(1,4)");
            }));
            const InspectorDocument* sa_doc = app.workspaceModal().activeDocument();
            CHECK(sa_doc != nullptr);
            if (sa_doc != nullptr && !sa_doc->depth_cache.empty()) {
                const auto& opts = sa_doc->depth_cache[0u].children;
                CHECK(opts.size() == 4u);
                if (opts.size() == 4u) {
                    CHECK(opts[0u].label == "(1)");
                    CHECK(opts[3u].label == "(4)");
                    CHECK(opts[0u].suffix == "1x1 struct (3 fields)");
                }
                // Element 2 (0-based), field 2 ('data') -> flat index 2*3 + 2 = 8
                CHECK(sa_doc->inspect_data.children.size() == 12u);
                if (sa_doc->inspect_data.children.size() > 8u) {
                    const keel::String& cplx_prev = sa_doc->inspect_data.children[8u].preview;
                    CHECK(cplx_prev.contains("complex double"));
                    CHECK(cplx_prev.contains("1+1i"));
                    CHECK(cplx_prev.contains("2-2i"));
                }
            }

            // Switch StructArray to Grid mode -> compact field summary renders and persists in IdeSessionState
            CHECK(drv.Click("Grid"));
            CHECK(pumpUntil(drv, app, [&]() {
                return app.workspaceModal().view().structViewMode() == InspectorArrayViewMode::Grid &&
                       drv.ContainsText("id=1, name='A'");
            }));
            {
                const IdeSessionState s_snap = app.captureSessionState(nullptr);
                CHECK(s_snap.inspector_struct_view_mode == InspectorArrayViewMode::Grid);
                const keel::String s_json = serializeIdeSessionJson(s_snap);
                IdeSessionState s_loaded{};
                CHECK(parseIdeSessionJson(s_json.as_ref(), s_loaded));
                CHECK(s_loaded.inspector_struct_view_mode == InspectorArrayViewMode::Grid);
            }
            CHECK(drv.Click("List"));
            drv.Settle(2u);
            CHECK(app.workspaceModal().view().structViewMode() == InspectorArrayViewMode::List);

            app.workspaceModal().close();
            drv.Settle(2u);
        }

        // ── Test 16: Table & Timetable Inspector (Real Dims/Bytes, Data Grid, RowNames, Units,
        //             Columns Summary + Lazy Stats, Drill-In, Inline Edit, CSV Headers & Persistence) ──
        {
            const keel::u64 gen_before = app.session().workspaceGeneration();
            keel::discard(app.session().eval(
                "t_data = table("
                "  [1; 2; 3; 4], "
                "  {'Alpha'; 'Beta'; 'Gamma'; 'Delta'}, "
                "  [12.5; 27.3; -4.1; 99.9], "
                "  [\"North\"; string(missing); \"East\"; \"West\"], "
                "  categorical({'low'; 'med'; 'high'; 'med'}), "
                "  [10.2, 0.5; NaN, 1.2; 15.8, -0.3; 22.1, 0.0], "
                "  {magic(3); struct('k', 42); [1+2i, 3-4i]; 'note'}, "
                "  'RowNames', {'Site_A', 'Site_B', 'Site_C', 'Site_D'}, "
                "  'VariableNames', {'ID', 'Name', 'Reading', 'Region', 'Level', 'XY', 'Payload'}"
                "); "
                "t_data.Properties.VariableUnits = {'#', '', 'mV', '', '', 'm', ''}; "
                "dt_vec = datetime(2026, 12, 14) + hours(0:3)'; "
                "tt_data = timetable(dt_vec, [21.4; 22.1; 21.8; 20.9], [101.3; 101.2; 101.0; 100.8], "
                "  'VariableNames', {'TempC', 'PressKPa'});",
                false, {}, {}, false
            ));
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() && app.session().workspaceGeneration() > gen_before;
            }));
            CHECK(app.session().lastEvalResponse().ok);

            const auto ws = app.session().workspace();
            auto findWs16 = [&](keel::StringRef name) -> const WorkspaceVarEntry* {
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == name) return &ws[i];
                }
                return nullptr;
            };
            const WorkspaceVarEntry* e_tdata = findWs16("t_data");
            const WorkspaceVarEntry* e_ttdata = findWs16("tt_data");
            const WorkspaceVarEntry* e_dt = findWs16("dt_vec");
            CHECK(e_tdata != nullptr && e_ttdata != nullptr && e_dt != nullptr);
            if (e_tdata != nullptr) {
                CHECK(e_tdata->class_name == "table");
                CHECK(e_tdata->dims.size() == 2u && e_tdata->dims[0u] == 4u && e_tdata->dims[1u] == 7u);
                CHECK(e_tdata->preview == "[4x7 table]");
                CHECK(e_tdata->bytes > 0u);
            }
            if (e_ttdata != nullptr) {
                CHECK(e_ttdata->class_name == "timetable");
                CHECK(e_ttdata->dims.size() == 2u && e_ttdata->dims[0u] == 4u && e_ttdata->dims[1u] == 2u);
                CHECK(e_ttdata->preview == "[4x2 timetable]");
                CHECK(e_ttdata->bytes > 0u);
            }
            if (e_dt != nullptr) {
                CHECK(e_dt->bytes > 0u);
            }

            // Open t_data in default Data mode -> verify Table metadata, breadcrumbs, RowNames, and zero lazy stats
            app.workspaceModal().view().setTableViewMode(InspectorTableViewMode::Data);
            app.workspaceModal().openVariable("t_data");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data &&
                       doc->inspect_data.node_kind == InspectNodeKind::Table &&
                       doc->matrix_view.isTableMode() &&
                       drv.Exists("Data") && drv.Exists("Columns") &&
                       drv.Exists("Reading") && drv.Exists("Site_A");
            }));
            const InspectorDocument* tdoc = app.workspaceModal().activeDocument();
            CHECK(tdoc != nullptr);
            if (tdoc != nullptr) {
                CHECK(!tdoc->inspect_data.is_timetable);
                CHECK(tdoc->inspect_data.has_row_names);
                CHECK(tdoc->inspect_data.table_columns.size() == 7u);
                if (tdoc->inspect_data.table_columns.size() == 7u) {
                    CHECK(tdoc->inspect_data.table_columns[2u].units == "mV");
                    CHECK(tdoc->inspect_data.table_columns[2u].is_numeric);
                    CHECK(tdoc->inspect_data.table_columns[2u].is_editable);
                    CHECK(tdoc->inspect_data.table_columns[5u].sub_cols == 2u);
                    CHECK(!tdoc->inspect_data.table_columns[5u].is_editable);
                    CHECK(tdoc->inspect_data.table_columns[6u].is_cell);
                }
                // Data mode must NOT compute unused column statistics
                CHECK(tdoc->inspect_data.children.size() == 7u);
                if (tdoc->inspect_data.children.size() == 7u) {
                    CHECK(!tdoc->inspect_data.children[2u].stats.has_basic);
                }
                // Breadcrumbs dropdown: 7 columns + .Properties
                CHECK(!tdoc->depth_cache.empty() && tdoc->depth_cache[0u].children.size() == 8u);
                if (!tdoc->depth_cache.empty() && tdoc->depth_cache[0u].children.size() == 8u) {
                    CHECK(tdoc->depth_cache[0u].children[0u].label == ".ID");
                    CHECK(tdoc->depth_cache[0u].children[7u].label == ".Properties");
                }
            }

            // Verify table tile contents, RowNames, cell_flags, and CSV header export
            VarTileRequest treq;
            treq.root = InspectRoot::workspaceVar("t_data");
            treq.row0 = 0u;
            treq.col0 = 0u;
            treq.rows = 4u;
            treq.cols = 7u;
            bool tile_done = false;
            bool tile_ok = false;
            VarTileResponse ttile{};
            keel::discard(app.session().requestTile(treq, [&](keel::u32, bool ok, VarTileResponse r, keel::StringRef) {
                tile_ok = ok;
                ttile = keel::move(r);
                tile_done = true;
            }));
            CHECK(pumpUntil(drv, app, [&]() { return tile_done; }));
            CHECK(tile_ok);
            CHECK(ttile.tile_rows == 4u && ttile.tile_cols == 7u);
            CHECK(ttile.row_labels.size() == 4u && ttile.row_labels[0u] == "Site_A" && ttile.row_labels[3u] == "Site_D");
            CHECK(ttile.string_cells.size() == 28u && ttile.cell_flags.size() == 28u);
            if (ttile.string_cells.size() == 28u && ttile.cell_flags.size() == 28u) {
                // Column-major: col*4 + row
                CHECK(ttile.string_cells[1u * 4u + 0u] == "'Alpha'");
                CHECK((ttile.cell_flags[1u * 4u + 0u] & kTileCellEditable) != 0u);
                CHECK(ttile.string_cells[2u * 4u + 2u] == "-4.1");
                CHECK(ttile.string_cells[3u * 4u + 1u] == "<missing>");
                CHECK((ttile.cell_flags[3u * 4u + 1u] & kTileCellMissing) != 0u);
                CHECK(ttile.string_cells[4u * 4u + 0u] == "low");
                CHECK(ttile.string_cells[4u * 4u + 2u] == "high");
                CHECK(ttile.string_cells[5u * 4u + 0u] == "[10.2 0.5]");
                CHECK((ttile.cell_flags[5u * 4u + 0u] & kTileCellDrillable) != 0u);
                CHECK(ttile.string_cells[6u * 4u + 0u].as_ref().starts_with("[3x3 double]"));
                CHECK((ttile.cell_flags[6u * 4u + 0u] & kTileCellDrillable) != 0u);
                CHECK((ttile.cell_flags[6u * 4u + 0u] & kTileCellEditable) == 0u);
                CHECK(ttile.string_cells[6u * 4u + 3u] == "'note'");
                CHECK((ttile.cell_flags[6u * 4u + 3u] & kTileCellEditable) != 0u);
            }

            // CSV & typed JSON clipboard serialization + JSON file export with TableColumnMeta
            if (tdoc != nullptr && tdoc->inspect_data.table_columns.size() == 7u) {
                const keel::ArrayRef<TableColumnMeta> tcols = tdoc->inspect_data.table_columns.as_ref();
                const MatrixCopySettings csv_cfg{MatrixCopyFormat::Csv, MatrixCopyPrecisionMode::Full, 15};
                const keel::String csv_txt = serializeTileForClipboard(ttile, NotationMode::Auto, 4, csv_cfg, tcols);
                CHECK(csv_txt.as_ref().starts_with("ID,Name,Reading,Region,Level,XY,Payload\n"));
                CHECK(csv_txt.contains("'Alpha',12.5,North,low"));

                const MatrixCopySettings json_cfg{MatrixCopyFormat::Json, MatrixCopyPrecisionMode::Full, 15};
                const keel::String json_txt = serializeTileForClipboard(ttile, NotationMode::Auto, 4, json_cfg, tcols);
                CHECK(json_txt.contains("\"ID\": 1,"));
                CHECK(json_txt.contains("\"Reading\": 12.5,"));
                CHECK(json_txt.contains("\"Reading\": -4.1,"));
                CHECK(json_txt.contains("\"Region\": null,"));
                CHECK(json_txt.contains("\"Level\": \"low\""));

                if (auto tmp_exp = keel::fs_create_temp_dir("nk_tbl_exp_"); tmp_exp.is_ok()) {
                    const keel::String json_path = keel::path_join(tmp_exp.value().as_ref(), "t_data.json");
                    keel::String write_err;
                    CHECK(writeMatrixExportFile(
                        MatrixExportFormat::Json,
                        json_path.as_ref(),
                        "t_data",
                        tdoc->inspect_data.self_meta,
                        ttile,
                        write_err,
                        tcols
                    ));
                    auto file_txt = keel::fs_read_text(json_path.as_ref());
                    CHECK(file_txt.is_ok());
                    if (file_txt.is_ok()) {
                        CHECK(file_txt.value().contains("\"columns\": [\"ID\", \"Name\", \"Reading\""));
                        CHECK(file_txt.value().contains("\"rowNames\": [\"Site_A\", \"Site_B\""));
                        CHECK(file_txt.value().contains("{\"ID\": 1, \"Name\": \"'Alpha'\", \"Reading\": 12.5"));
                        CHECK(file_txt.value().contains("\"Region\": null"));
                    }
                    keel::discard(keel::fs_remove_all(tmp_exp.value().as_ref()));
                }
            }

            // Switch to Columns mode -> verify persistence and lazy statistics fetch for numeric columns
            const keel::u32 prev_list_cols = app.workspaceModal().view().listColumnsMask();
            app.workspaceModal().view().setListColumnsMask(
                prev_list_cols |
                keel::to_underlying(VarTableColFlag::Min) |
                keel::to_underlying(VarTableColFlag::Max)
            );
            CHECK(drv.Click("Columns"));
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return app.workspaceModal().view().tableViewMode() == InspectorTableViewMode::Columns &&
                       doc != nullptr && doc->has_data &&
                       doc->inspect_data.children.size() == 7u &&
                       doc->inspect_data.children[2u].stats.has_basic;
            }));
            const InspectorDocument* tcols_doc = app.workspaceModal().activeDocument();
            if (tcols_doc != nullptr && tcols_doc->inspect_data.children.size() == 7u) {
                CHECK(keel::abs(tcols_doc->inspect_data.children[2u].stats.min_val - (-4.1)) < 1e-9);
                CHECK(keel::abs(tcols_doc->inspect_data.children[2u].stats.max_val - 99.9) < 1e-9);
            }
            {
                const IdeSessionState t_snap = app.captureSessionState(nullptr);
                CHECK(t_snap.inspector_table_view_mode == InspectorTableViewMode::Columns);
                const keel::String t_json = serializeIdeSessionJson(t_snap);
                IdeSessionState t_loaded{};
                CHECK(parseIdeSessionJson(t_json.as_ref(), t_loaded));
                CHECK(t_loaded.inspector_table_view_mode == InspectorTableViewMode::Columns);
            }
            CHECK(drv.Click("Data"));
            drv.Settle(2u);
            CHECK(app.workspaceModal().view().tableViewMode() == InspectorTableViewMode::Data);
            app.workspaceModal().view().setListColumnsMask(prev_list_cols);

            // Inline mutation on table numeric cell (Reading(2) = 42.5) and cell column (Name{2} = 'Beta2')
            {
                MutateVarRequest mr1;
                mr1.kind = MutateKind::SetCellExpr;
                mr1.root = InspectRoot::workspaceVar("t_data");
                mr1.row = 1u;
                mr1.col = 2u;
                mr1.new_name = keel::String::from("42.5");
                bool m1_done = false;
                MutateVarResponse m1_resp{};
                keel::discard(app.session().mutateVar(mr1, [&](keel::u32, MutateVarResponse r) {
                    m1_resp = keel::move(r);
                    m1_done = true;
                }));
                CHECK(pumpUntil(drv, app, [&]() { return m1_done; }));
                CHECK(m1_resp.ok);

                MutateVarRequest mr2;
                mr2.kind = MutateKind::SetCellExpr;
                mr2.root = InspectRoot::workspaceVar("t_data");
                mr2.row = 1u;
                mr2.col = 1u;
                mr2.new_name = keel::String::from("'Beta2'");
                bool m2_done = false;
                MutateVarResponse m2_resp{};
                keel::discard(app.session().mutateVar(mr2, [&](keel::u32, MutateVarResponse r) {
                    m2_resp = keel::move(r);
                    m2_done = true;
                }));
                CHECK(pumpUntil(drv, app, [&]() { return m2_done; }));
                CHECK(m2_resp.ok);

                bool rt_done = false;
                VarTileResponse rt{};
                keel::discard(app.session().requestTile(treq, [&](keel::u32, bool, VarTileResponse r, keel::StringRef) {
                    rt = keel::move(r);
                    rt_done = true;
                }));
                CHECK(pumpUntil(drv, app, [&]() { return rt_done; }));
                if (rt.string_cells.size() == 28u) {
                    CHECK(rt.string_cells[1u * 4u + 1u] == "'Beta2'");
                    CHECK(rt.string_cells[2u * 4u + 1u] == "42.5");
                }
            }

            // Drill-in paths: t_data.Reading, t_data.Payload{1}, t_data.Properties
            {
                InspectStep s_col{StepKind::Field, 0u, keel::String::from("Reading")};
                app.workspaceModal().view().openVariable("t_data", keel::ArrayRef<InspectStep>(&s_col, 1u));
                CHECK(pumpUntil(drv, app, [&]() {
                    const InspectorDocument* doc = app.workspaceModal().activeDocument();
                    return doc && doc->has_data &&
                           doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar &&
                           doc->inspect_data.self_meta.dtype == WireDType::Float64 &&
                           drv.Exists("42.5000");
                }));

                InspectStep s_cell[2] = {
                    InspectStep{StepKind::Field, 0u, keel::String::from("Payload")},
                    InspectStep{StepKind::CellElem, 0u, {}}
                };
                app.workspaceModal().view().openVariable("t_data", keel::ArrayRef<InspectStep>(s_cell, 2u));
                CHECK(pumpUntil(drv, app, [&]() {
                    const InspectorDocument* doc = app.workspaceModal().activeDocument();
                    return doc && doc->has_data &&
                           doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar &&
                           doc->inspect_data.self_meta.dims.size() == 2u &&
                           doc->inspect_data.self_meta.dims[0u] == 3u &&
                           doc->inspect_data.self_meta.dims[1u] == 3u;
                }));

                InspectStep s_props{StepKind::Field, 0u, keel::String::from("Properties")};
                app.workspaceModal().view().openVariable("t_data", keel::ArrayRef<InspectStep>(&s_props, 1u));
                CHECK(pumpUntil(drv, app, [&]() {
                    const InspectorDocument* doc = app.workspaceModal().activeDocument();
                    return doc && doc->has_data &&
                           doc->inspect_data.node_kind == InspectNodeKind::StructScalar &&
                           drv.Exists("VariableNames") && drv.Exists("VariableUnits");
                }));
            }

            // Timetable inspection: leading Time column with real formatted datetimes (not <datetime>)
            app.workspaceModal().openVariable("tt_data");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data &&
                       doc->inspect_data.node_kind == InspectNodeKind::Table &&
                       doc->inspect_data.is_timetable &&
                       doc->inspect_data.table_columns.size() == 3u &&
                       drv.Exists("Time") && drv.Exists("TempC") && drv.Exists("14-Dec-2026");
            }));
            const InspectorDocument* tt_doc = app.workspaceModal().activeDocument();
            if (tt_doc != nullptr && tt_doc->inspect_data.table_columns.size() == 3u) {
                CHECK(tt_doc->inspect_data.table_columns[0u].is_time_col);
                CHECK(!tt_doc->inspect_data.table_columns[0u].is_editable);
                CHECK(tt_doc->inspect_data.table_columns[1u].name == "TempC");
            }
            VarTileRequest tt_treq;
            tt_treq.root = InspectRoot::workspaceVar("tt_data");
            tt_treq.row0 = 0u;
            tt_treq.col0 = 0u;
            tt_treq.rows = 4u;
            tt_treq.cols = 3u;
            bool tt_tile_done = false;
            VarTileResponse tt_tile{};
            keel::discard(app.session().requestTile(tt_treq, [&](keel::u32, bool, VarTileResponse r, keel::StringRef) {
                tt_tile = keel::move(r);
                tt_tile_done = true;
            }));
            CHECK(pumpUntil(drv, app, [&]() { return tt_tile_done; }));
            CHECK(tt_tile.tile_rows == 4u && tt_tile.tile_cols == 3u);
            if (tt_tile.string_cells.size() == 12u) {
                CHECK(tt_tile.string_cells[0u].contains("14-Dec-2026"));
                CHECK(tt_tile.string_cells[1u].contains("01:00:00"));
                CHECK(!tt_tile.string_cells[0u].contains("<datetime>"));
                CHECK(tt_tile.string_cells[1u * 4u + 0u] == "21.4");
            }

            app.workspaceModal().close();
            drv.Settle(2u);
        }

        // ── Test 17: Full `inspect_types_showcase.m` (Plugin ABI / NativePayload vtable)
        //             & Disconnect / 1-Click Restart Engine Recovery ──────────────────
        {
            // Locate `examples/inspect_types_showcase.m` relative to this test source file.
            const keel::String showcase_path = keel::path_normalize(
                keel::path_join(keel::path_dirname(__FILE__), "..", "examples", "inspect_types_showcase.m").as_ref()
            );
            CHECK(keel::fs_exists(showcase_path.as_ref()));
            auto showcase_text = keel::fs_read_text(showcase_path.as_ref());
            CHECK(showcase_text.is_ok());
            if (showcase_text.is_ok()) {
                const keel::u64 gen_before = app.session().workspaceGeneration();
                const keel::String showcase_dir = keel::String::from(keel::path_dirname(showcase_path.as_ref()));
                keel::discard(app.session().eval(
                    showcase_text.value().as_ref(),
                    false,
                    showcase_dir.as_ref(),
                    showcase_path.as_ref(),
                    false
                ));
                CHECK(pumpUntil(drv, app, [&]() {
                    return !app.session().isBusy() && app.session().workspaceGeneration() > gen_before;
                }, 10000ULL));
                CHECK(app.session().isConnected());
                CHECK(app.session().lastEvalResponse().ok);

                const auto ws = app.session().workspace();
                CHECK(ws.size() >= 65u);
                auto findWs17 = [&](keel::StringRef name) -> const WorkspaceVarEntry* {
                    for (keel::usize i = 0u; i < ws.size(); ++i) {
                        if (ws[i].name == name) return &ws[i];
                    }
                    return nullptr;
                };
                const WorkspaceVarEntry* e_cplx_s = findWs17("t03_complex_scalar");
                const WorkspaceVarEntry* e_cplx_i = findWs17("t03_complex_pure_imag");
                const WorkspaceVarEntry* e_cplx_m = findWs17("t03_complex_mat");
                const WorkspaceVarEntry* e_sym = findWs17("t11_obj_sym");
                const WorkspaceVarEntry* e_tf = findWs17("t11_obj_tf");
                const WorkspaceVarEntry* e_ss = findWs17("t11_obj_ss");
                const WorkspaceVarEntry* e_tbl = findWs17("t11_obj_table");
                const WorkspaceVarEntry* e_tbl_rich = findWs17("t11_obj_table_rich");
                const WorkspaceVarEntry* e_tt = findWs17("t11_obj_timetable");
                const WorkspaceVarEntry* e_map = findWs17("t11_obj_map");
                const WorkspaceVarEntry* e_dict = findWs17("t11_obj_dict");
                const WorkspaceVarEntry* e_sp = findWs17("t12_sparse_mat");
                const WorkspaceVarEntry* e_sp_c = findWs17("t12_sparse_complex");
                const WorkspaceVarEntry* e_sp_l = findWs17("t12_sparse_logical");
                CHECK(e_cplx_s != nullptr && e_cplx_i != nullptr && e_cplx_m != nullptr);
                CHECK(e_sym != nullptr && e_tf != nullptr && e_ss != nullptr);
                CHECK(e_tbl != nullptr && e_tbl_rich != nullptr && e_tt != nullptr);
                CHECK(e_map != nullptr && e_dict != nullptr);
                CHECK(e_sp != nullptr && e_sp_c != nullptr && e_sp_l != nullptr);
                if (e_cplx_s != nullptr) {
                    CHECK(e_cplx_s->class_name == "complex double");
                }
                if (e_cplx_i != nullptr) {
                    CHECK(e_cplx_i->class_name == "complex double");
                }
                if (e_cplx_m != nullptr) {
                    CHECK(e_cplx_m->class_name == "complex double");
                }
                if (e_sp != nullptr) {
                    CHECK(e_sp->class_name == "sparse double");
                }
                if (e_sp_c != nullptr) {
                    CHECK(e_sp_c->class_name == "sparse complex double");
                }
                if (e_sp_l != nullptr) {
                    CHECK(e_sp_l->class_name == "sparse logical");
                }
                if (e_tbl != nullptr) {
                    CHECK(e_tbl->preview == "[4x4 table]");
                    CHECK(e_tbl->bytes > 0u);
                }
                if (e_tt != nullptr) {
                    CHECK(e_tt->preview == "[4x2 timetable]");
                    CHECK(e_tt->bytes > 0u);
                }
                if (e_map != nullptr) {
                    CHECK(e_map->bytes > 0u);
                }
                if (e_dict != nullptr) {
                    CHECK(e_dict->bytes > 0u);
                }

                // Complex single display class + Inspector breadcrumb suffix (no "complex complex" double prefix)
                const keel::u64 gen_cs = app.session().workspaceGeneration();
                keel::discard(app.session().eval("cs_probe = single(1 + 2i);"));
                CHECK(pumpUntil(drv, app, [&]() {
                    return !app.session().isBusy() && app.session().workspaceGeneration() > gen_cs;
                }));
                {
                    const auto ws_cs = app.session().workspace();
                    const WorkspaceVarEntry* e_cs = nullptr;
                    for (keel::usize i = 0u; i < ws_cs.size(); ++i) {
                        if (ws_cs[i].name == "cs_probe") {
                            e_cs = &ws_cs[i];
                            break;
                        }
                    }
                    CHECK(e_cs != nullptr);
                    if (e_cs != nullptr) {
                        CHECK(e_cs->class_name == "complex single");
                    }
                }

                app.workspaceModal().openVariable("t09_struct_scalar");
                CHECK(pumpUntil(drv, app, [&]() {
                    const InspectorDocument* doc = app.workspaceModal().activeDocument();
                    return doc && doc->has_data &&
                           doc->inspect_data.node_kind == InspectNodeKind::StructScalar &&
                           !doc->depth_cache.empty();
                }));
                if (const InspectorDocument* st_doc = app.workspaceModal().activeDocument();
                    st_doc != nullptr && !st_doc->depth_cache.empty()) {
                    bool found_cplx_opt = false;
                    for (keel::usize i = 0u; i < st_doc->depth_cache[0u].children.size(); ++i) {
                        const auto& opt = st_doc->depth_cache[0u].children[i];
                        if (opt.label == ".cplx") {
                            found_cplx_opt = true;
                            CHECK(opt.suffix == "1x1 complex double");
                            CHECK(!opt.suffix.contains("complex complex"));
                            break;
                        }
                    }
                    CHECK(found_cplx_opt);
                }
                app.workspaceModal().close();
                drv.Settle(2u);
            }

            // While connected: toolbar exposes restart button, disconnected banners are absent.
            CHECK(app.toolbar().runControls().restartButtonId().IsValid());
            CHECK(!drv.Exists("Engine disconnected"));
            CHECK(!drv.Exists("Restart Engine"));

            // 17a. Disconnect while Variable Inspector modal is open -> modal shows
            //      "Engine disconnected" + "Restart Engine" button; clicking it reconnects!
            app.workspaceModal().openVariable("t11_obj_table");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->inspect_data.node_kind == InspectNodeKind::Table;
            }));
            app.session().stop();
            drv.Settle(2u);
            CHECK(!app.session().isConnected());
            CHECK(drv.Exists("Engine disconnected"));
            CHECK(drv.Exists("Restart Engine"));

            // Click the Inspector modal's "Restart Engine" button (modal is rendered last / topmost overlay)
            const keel::usize restart_lbl_cnt = drv.CountText("Restart Engine");
            CHECK(restart_lbl_cnt >= 1u);
            if (restart_lbl_cnt >= 1u) {
                drv.Click(drv.GetBounds("Restart Engine", restart_lbl_cnt - 1u).Center());
            }
            CHECK(pumpUntil(drv, app, [&]() {
                return app.session().isConnected();
            }, 8000ULL));
            app.workspaceModal().close();
            drv.Settle(2u);

            // 17b. Disconnect with main workspace visible -> Toolbar shows "Restart",
            //      Command Window and StatusBar both show "Restart Engine"; clicking Toolbar "Restart"
            //      restarts child engine and restores full eval capability!
            app.session().stop();
            drv.Settle(2u);
            CHECK(!app.session().isConnected());
            CHECK(drv.Exists("Engine disconnected"));
            CHECK(drv.Exists("Restart"));
            CHECK(drv.CountText("Restart Engine") >= 2u); // Command Window banner + StatusBar action

            const guikit::Rect tb_restart_r = drv.GetBounds(app.toolbar().runControls().restartButtonId());
            CHECK(tb_restart_r.w > 20.0f && tb_restart_r.h > 10.0f);
            drv.Click(tb_restart_r.Center());
            CHECK(pumpUntil(drv, app, [&]() {
                return app.session().isConnected();
            }, 8000ULL));
            CHECK(!drv.Exists("Engine disconnected"));

            bool saw_restart_log = false;
            for (keel::usize li = 0u; li < app.session().consoleBuffer().LineCount(); ++li) {
                if (app.session().consoleBuffer().Line(li).text.contains("Engine restarted and connected")) {
                    saw_restart_log = true;
                    break;
                }
            }
            CHECK(saw_restart_log);

            const keel::u64 gen_after_restart = app.session().workspaceGeneration();
            keel::discard(app.session().eval("restart_probe = 12345;", false, {}, {}, false));
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().isBusy() || app.session().workspaceGeneration() <= gen_after_restart) {
                    return false;
                }
                const auto ws2 = app.session().workspace();
                for (keel::usize i = 0u; i < ws2.size(); ++i) {
                    if (ws2[i].name == "restart_probe") {
                        return ws2[i].preview == "12345";
                    }
                }
                return false;
            }));
            CHECK(app.session().lastEvalResponse().ok);
        }

        // ── Test 18: Multi-Line Command Window (`...` continuation, `for..end`,
        //             configurable `InsertBlock` vs `ExecuteCompleteBlocks` paste) ───
        {
            const guikit::Id cmd_id = app.terminalPanel().terminalId();
            CHECK(cmd_id.IsValid());
            const guikit::Rect cmd_rect = drv.GetBounds(cmd_id);
            CHECK(cmd_rect.w > 40.0f && cmd_rect.h > 40.0f);
            drv.Click(cmd_rect.Center());
            CHECK(drv.GetContext().IsFocused(cmd_id));

            auto findWs18 = [&](keel::StringRef name) -> keel::Optional<WorkspaceVarEntry> {
                const auto ws = app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == name) {
                        WorkspaceVarEntry copy{};
                        copy.name = ws[i].name.clone();
                        copy.class_name = ws[i].class_name.clone();
                        copy.preview = ws[i].preview.clone();
                        return copy;
                    }
                }
                return keel::kNullOpt;
            };

            // 18a. Interactive `...` continuation
            CHECK(!app.terminalPanel().autoExecuteOnPaste());
            const keel::u64 gen0 = app.session().workspaceGeneration();
            drv.TypeText("ml_a = 10 + ...");
            drv.PressKey(guikit::Key::Enter);
            drv.Settle(2u);
            CHECK(app.session().consoleBuffer().Input() == "ml_a = 10 + ...\n");
            CHECK(app.session().workspaceGeneration() == gen0);
            drv.TypeText("5;");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().isBusy() || app.session().workspaceGeneration() <= gen0) return false;
                const auto e = findWs18("ml_a");
                return e.has_value() && e->preview == "15";
            }));

            // 18b. Interactive `for ... end` multi-line block
            const keel::u64 gen1 = app.session().workspaceGeneration();
            drv.TypeText("ml_sum = 0; for k = 1:4");
            drv.PressKey(guikit::Key::Enter);
            drv.TypeText("ml_sum = ml_sum + k;");
            drv.PressKey(guikit::Key::Enter);
            drv.Settle(2u);
            CHECK(app.session().workspaceGeneration() == gen1);
            drv.TypeText("end");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().isBusy() || app.session().workspaceGeneration() <= gen1) return false;
                const auto e = findWs18("ml_sum");
                return e.has_value() && e->preview == "10";
            }));

            // 18c. Default safe `InsertBlock` paste: multi-line `table( ... )` lands in prompt without auto-running
            const keel::u64 gen2 = app.session().workspaceGeneration();
            drv.GetContext().SetClipboardText("ml_tbl = table( ...\r\n  [1; 2], ...\r\n  {'A'; 'B'} ...\r\n);\r\n");
            drv.PressChord(guikit::Key::V, {.ctrl = true});
            drv.Settle(2u);
            CHECK(app.session().workspaceGeneration() == gen2);
            CHECK(app.session().consoleBuffer().Input() == "ml_tbl = table( ...\n  [1; 2], ...\n  {'A'; 'B'} ...\n);");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().isBusy() || app.session().workspaceGeneration() <= gen2) return false;
                const auto e = findWs18("ml_tbl");
                return e.has_value() && e->class_name == "table" && e->preview == "[2x2 table]";
            }));

            // 18d. Configurable `console_auto_execute_paste = true`: persisted in IdeSessionState & executes complete multi-line blocks
            app.terminalPanel().setAutoExecuteOnPaste(true);
            {
                const IdeSessionState snap = app.captureSessionState(nullptr);
                CHECK(snap.terminal_auto_execute_paste);
                const keel::String json = serializeIdeSessionJson(snap);
                IdeSessionState parsed{};
                CHECK(parseIdeSessionJson(json.as_ref(), parsed));
                CHECK(parsed.terminal_auto_execute_paste);
            }
            drv.Settle(1u);
            const keel::u64 gen3 = app.session().workspaceGeneration();
            drv.GetContext().SetClipboardText("ml_p1 = 2 + ... comment\n  3;\nml_p2 = 7;\n");
            drv.PressChord(guikit::Key::V, {.ctrl = true});
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().isBusy() || app.session().workspaceGeneration() <= gen3) return false;
                const auto e1 = findWs18("ml_p1");
                const auto e2 = findWs18("ml_p2");
                return e1.has_value() && e1->preview == "5" && e2.has_value() && e2->preview == "7";
            }));
            CHECK(app.session().consoleBuffer().Input().empty());
            app.terminalPanel().setAutoExecuteOnPaste(false);
        }

        // ── Test 19: `clc` / `home` Clear Command Window (normal eval, mid-command, & debug `K>>`) ──
        {
            const guikit::Id cmd_id = app.terminalPanel().terminalId();
            CHECK(cmd_id.IsValid());
            const guikit::Rect cmd_rect = drv.GetBounds(cmd_id);
            CHECK(cmd_rect.w > 40.0f && cmd_rect.h > 40.0f);
            drv.Click(cmd_rect.Center());
            CHECK(drv.GetContext().IsFocused(cmd_id));

            // 19a. Standalone `clc` clears transcript while preserving command history (`Up` recalls `clc`)
            CHECK(app.session().consoleBuffer().LineCount() > 0u);
            const keel::usize hist_before = app.session().consoleBuffer().History().size();
            const keel::u64 epoch_before = app.session().consoleBuffer().ClearEpoch();
            drv.TypeText("clc");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() &&
                       app.session().consoleBuffer().ClearEpoch() > epoch_before;
            }));
            drv.Settle(2u);
            CHECK(app.session().consoleBuffer().LineCount() == 0u);
            CHECK(app.session().consoleBuffer().History().size() >= hist_before + 1u);
            drv.PressKey(guikit::Key::Up);
            drv.Settle(1u);
            CHECK(app.session().consoleBuffer().Input() == "clc");
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(1u);
            CHECK(app.session().consoleBuffer().Input().empty());

            // 19b. Mid-command `disp('before_clc_probe'); clc; disp('after_clc_probe');` keeps only output after `clc`
            const keel::u64 epoch_mid = app.session().consoleBuffer().ClearEpoch();
            drv.TypeText("disp('before_clc_probe'); clc; disp('after_clc_probe');");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() &&
                       app.session().consoleBuffer().ClearEpoch() > epoch_mid &&
                       app.session().transcript().contains("after_clc_probe");
            }));
            drv.Settle(2u);
            const keel::String tx_mid = app.session().transcript();
            CHECK(tx_mid.contains("after_clc_probe"));
            CHECK(!tx_mid.contains("before_clc_probe"));
            CHECK(drv.ContainsText("after_clc_probe"));
            CHECK(!drv.ContainsText("before_clc_probe"));

            // 19c. Debug-paused `K>> clc` clears Command Window without leaving stale lines
            DebugStartRequest dreq;
            dreq.code = keel::String::from("dbg_clc_a = 1;\ndbg_clc_b = 2;\n");
            dreq.breakpoints.push_back(2u);
            keel::discard(app.session().debugStart(dreq));
            CHECK(pumpUntil(drv, app, [&]() {
                return app.session().isDebugPaused();
            }));
            drv.Click(drv.GetBounds(cmd_id).Center());
            drv.TypeText("disp('dbg_stale_line')");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() &&
                       app.session().transcript().contains("dbg_stale_line");
            }));
            const keel::u64 epoch_dbg = app.session().consoleBuffer().ClearEpoch();
            drv.TypeText("clc");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() &&
                       app.session().consoleBuffer().ClearEpoch() > epoch_dbg;
            }));
            drv.Settle(2u);
            CHECK(app.session().consoleBuffer().LineCount() == 0u);

            DebugStepRequest stop_req;
            stop_req.action = WireDebugAction::Stop;
            keel::discard(app.session().debugStep(stop_req));
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isDebugPaused();
            }));

            // 19d. Expanded Command Window modal preserves direct console focus (`IsFocused` / `IsFocusWithin`)
            CHECK(app.dockLayout().ExpandPanel("terminal", false));
            drv.Settle(2u);
            CHECK(app.dockLayout().HasExpandedPanel());
            const guikit::Rect exp_cmd_rect = drv.GetBounds(cmd_id);
            CHECK(exp_cmd_rect.w > 40.0f && exp_cmd_rect.h > 40.0f);
            drv.Click(exp_cmd_rect.Center());
            drv.Settle(2u);
            CHECK(drv.GetContext().IsFocused(cmd_id));
            CHECK(drv.GetContext().IsFocusWithin(cmd_id));
            drv.TypeText("disp('expanded_focus_ok')");
            drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() &&
                       app.session().transcript().contains("expanded_focus_ok");
            }));
            drv.Settle(2u);
            CHECK(drv.GetContext().IsFocused(cmd_id));
            app.dockLayout().RestoreExpanded();
            drv.Settle(2u);
        }

        // ── Test 20: Running a Function File in Editor matches MATLAB (`>> fn`, `Not enough input arguments.`) ──
        {
            auto fn_dir_res = keel::fs_create_temp_dir("nk_ide_fn_run_");
            CHECK(fn_dir_res.is_ok());
            if (fn_dir_res.is_ok()) {
                const keel::String fn_dir = fn_dir_res.value().clone();
                const keel::String prev_cwd_restore = keel::String::from(app.session().cwd());
                const keel::String req_fn_path = keel::path_join(fn_dir.as_ref(), "sim_req_args.m");
                const keel::String zero_fn_path = keel::path_join(fn_dir.as_ref(), "sim_zero_args.m");
                CHECK(keel::fs_write_text(
                    req_fn_path.as_ref(),
                    "function out = sim_req_args(a, b)\n"
                    "  out = a + b;\n"
                    "end\n"
                ).is_ok());
                CHECK(keel::fs_write_text(
                    zero_fn_path.as_ref(),
                    "function y = sim_zero_args()\n"
                    "  disp('zero_fn_executed');\n"
                    "  y = 77;\n"
                    "end\n"
                ).is_ok());

                // 20a. Function with required args -> echoes `>> sim_req_args` and reports `Not enough input arguments.`
                CHECK(app.editorPanel().openFile(req_fn_path.as_ref()));
                drv.Settle(2u);
                app.session().clearTranscript();
                const keel::u64 err_rev0 = app.session().evalErrorRevision();
                app.editorPanel().runActiveScript(app.session(), false);
                CHECK(pumpUntil(drv, app, [&]() {
                    return !app.session().isBusy() && app.session().evalErrorRevision() > err_rev0;
                }));
                drv.Settle(2u);
                CHECK(!app.session().lastEvalResponse().ok);
                CHECK(app.session().lastEvalResponse().error_id == "numkit:minrhs");
                CHECK(app.session().lastEvalResponse().error_line == 2);
                const keel::String tx_req = app.session().transcript();
                CHECK(tx_req.contains(">> sim_req_args"));
                CHECK(!tx_req.contains("run '"));
                CHECK(tx_req.contains("Not enough input arguments."));

                // 20b. 0-arg function -> echoes `>> sim_zero_args`, runs body, and sets `ans = 77`
                CHECK(app.editorPanel().openFile(zero_fn_path.as_ref()));
                drv.Settle(2u);
                app.session().clearTranscript();
                const keel::u64 ws_gen0 = app.session().workspaceGeneration();
                app.editorPanel().runActiveScript(app.session(), false);
                CHECK(pumpUntil(drv, app, [&]() {
                    return !app.session().isBusy() && app.session().workspaceGeneration() > ws_gen0;
                }));
                drv.Settle(2u);
                CHECK(app.session().lastEvalResponse().ok);
                const keel::String tx_zero = app.session().transcript();
                CHECK(tx_zero.contains(">> sim_zero_args"));
                CHECK(tx_zero.contains("zero_fn_executed"));

                if (!prev_cwd_restore.empty() && keel::fs_is_dir(prev_cwd_restore.as_ref())) {
                    keel::discard(app.session().setCwd(prev_cwd_restore.as_ref()));
                    CHECK(pumpUntil(drv, app, [&]() {
                        return keel::fs_same_file(app.session().cwd(), prev_cwd_restore.as_ref());
                    }));
                }
                keel::discard(keel::fs_remove_all(fn_dir.as_ref()));
            }
        }

        // ── Test 21: Right/Left/Bottom sidebar toggle buttons, session reload, and corrupted tab auto-heal ──
        {
            // 21a. Standard A (VS Code / JetBrains): unchecking Figures Preview via View menu removes it completely;
            //      toggleRightSidebar() never resurrects disabled View panels (it opens/closes an Empty Edge Slot),
            //      while re-enabling View -> Figures Preview docks it on the RIGHT (replacing any open empty slot)!
            app.figuresPanel().setColumns(1u);
            app.resetLayout();
            drv.Settle(2u);
            CHECK(app.isRightSidebarOpen());
            auto clickViewMenuFiguresItem = [&]() -> bool {
                const auto texts = drv.RenderedTexts();
                for (keel::usize ti = texts.size(); ti > 0u; --ti) {
                    const guikit::FoundText& ft = texts[ti - 1u];
                    if (ft.Text() == "Figures") {
                        drv.Click(ft.bounds.Center());
                        return true;
                    }
                }
                return false;
            };

            CHECK(drv.Click("Layout"));
            drv.Settle(2u);
            CHECK(clickViewMenuFiguresItem());
            drv.Settle(2u);
            if (drv.GetContext().GetOpenPopupId().IsValid()) {
                drv.PressKey(guikit::Key::Escape);
                drv.Settle(2u);
            }
            CHECK(!app.isRightSidebarOpen());
            CHECK(!app.dockLayout().HasPanel("figures"));

            const IdeSessionState saved_without_figs = app.captureSessionState();
            CHECK(!saved_without_figs.show_figures);
            app.applySessionState(saved_without_figs);
            drv.Settle(2u);
            CHECK(!app.isRightSidebarOpen());
            CHECK(!app.dockLayout().HasPanel("figures"));

            // Clicking Right Sidebar toggle opens an empty drop slot, NOT the disabled Figures Preview!
            app.toggleRightSidebar();
            drv.Settle(2u);
            CHECK(app.isRightSidebarOpen());
            CHECK(app.dockLayout().HasEmptyEdgeSlot(guikit::DockSide::Right));
            CHECK(!app.dockLayout().HasPanel("figures"));
            CHECK(drv.Exists("Drag a panel here"));

            // Re-enabling View -> Figures Preview replaces the open empty right slot and docks on the RIGHT
            CHECK(drv.Click("Layout"));
            drv.Settle(2u);
            CHECK(clickViewMenuFiguresItem());
            drv.Settle(2u);
            if (drv.GetContext().GetOpenPopupId().IsValid()) {
                drv.PressKey(guikit::Key::Escape);
                drv.Settle(2u);
            }
            CHECK(!app.dockLayout().HasEmptyEdgeSlot(guikit::DockSide::Right));
            CHECK(app.isRightSidebarOpen());
            CHECK(app.dockLayout().HasDockedPanel("figures"));
            const keel::u32 fig_n = app.dockLayout().FindPanelNode("figures");
            const keel::u32 files_n = app.dockLayout().FindPanelNode("filesystem");
            CHECK(fig_n != guikit::kDockInvalidNode && files_n != guikit::kDockInvalidNode && fig_n != files_n);
            CHECK(app.dockLayout().Nodes()[files_n].panelIds.size() == 1u);
            CHECK(app.dockLayout().Nodes()[fig_n].panelIds.size() == 1u);
            CHECK(app.dockLayout().Nodes()[app.dockLayout().RootIndex()].second == fig_n);
            const guikit::Rect figs_ctrl_r = drv.GetBounds("1x");
            const guikit::Rect files_ctrl_r = drv.GetBounds("Filter files...");
            CHECK(figs_ctrl_r.w > 1.0f && files_ctrl_r.w > 1.0f);
            CHECK(figs_ctrl_r.x > files_ctrl_r.Right() + 400.0f);

            // 21b. Collapse & expand right sidebar keeps Figures Preview on the right
            app.toggleRightSidebar();
            drv.Settle(2u);
            CHECK(!app.isRightSidebarOpen());
            app.toggleRightSidebar();
            drv.Settle(2u);
            CHECK(app.isRightSidebarOpen());
            const guikit::Rect figs_ctrl_r2 = drv.GetBounds("1x");
            CHECK(figs_ctrl_r2.w > 1.0f);
            CHECK(figs_ctrl_r2.x > files_ctrl_r.Right() + 400.0f);

            // 21c. Corrupted/legacy saved layout with `files`, `command`, `legacy_ghost`, and `figures` merged into tab
            //      migrates legacy tokens, prunes unknown panels, and auto-heals to right edge on applySessionState
            IdeSessionState corrupted = app.captureSessionState();
            const ScriptDocument* active_d = app.editorPanel().activeDocument();
            CHECK(active_d != nullptr);
            if (active_d != nullptr) {
                keel::String bad_layout = keel::format(
                    "H(0.22,V(0.5,T(1;files,figures),T(0;workspace,legacy_ghost)),V(0.7,T(0;{}),T(0;command)))",
                    active_d->dock_id.as_ref()
                );
                corrupted.dock_layout = keel::move(bad_layout);
                corrupted.show_figures = true;
                app.applySessionState(corrupted);
                drv.Settle(2u);

                CHECK(!app.dockLayout().HasPanel("files"));
                CHECK(!app.dockLayout().HasPanel("command"));
                CHECK(!app.dockLayout().HasPanel("legacy_ghost"));
                CHECK(app.dockLayout().FindPanelNode("terminal") != guikit::kDockInvalidNode);
                const keel::u32 healed_fig = app.dockLayout().FindPanelNode("figures");
                const keel::u32 healed_files = app.dockLayout().FindPanelNode("filesystem");
                CHECK(healed_fig != guikit::kDockInvalidNode && healed_files != guikit::kDockInvalidNode);
                CHECK(healed_fig != healed_files);
                CHECK(app.dockLayout().Nodes()[healed_files].panelIds.size() == 1u);
                CHECK(app.dockLayout().Nodes()[healed_fig].panelIds.size() == 1u);
                CHECK(app.dockLayout().Nodes()[app.dockLayout().FindPanelNode("workspace")].panelIds.size() == 1u);
                CHECK(app.dockLayout().Nodes()[app.dockLayout().RootIndex()].second == healed_fig);
                const guikit::Rect healed_figs_r = drv.GetBounds("1x");
                const guikit::Rect healed_files_r = drv.GetBounds("Filter files...");
                CHECK(healed_figs_r.w > 1.0f && healed_files_r.w > 1.0f);
                CHECK(healed_figs_r.x > healed_files_r.Right() + 400.0f);
            }

            // 21d. Left sidebar toggle expands when both files & workspace were individually collapsed
            const keel::u32 fn_l = app.dockLayout().FindPanelNode("filesystem");
            const keel::u32 wn_l = app.dockLayout().FindPanelNode("workspace");
            CHECK(fn_l != guikit::kDockInvalidNode && wn_l != guikit::kDockInvalidNode);
            CHECK(app.dockLayout().SetNodeCollapsed(fn_l, true));
            CHECK(app.dockLayout().SetNodeCollapsed(wn_l, true));
            drv.Settle(2u);
            CHECK(!app.isLeftSidebarOpen());
            app.toggleLeftSidebar();
            drv.Settle(2u);
            CHECK(app.isLeftSidebarOpen());
            CHECK(!app.dockLayout().IsPanelCollapsed("filesystem"));
            CHECK(!app.dockLayout().IsPanelCollapsed("workspace"));
        }

        // ── Test 22: Spatial Dock Edge Regions (Left/Bottom/Right) & transient Empty Edge Slots ──
        {
            app.figuresPanel().setColumns(1u);
            app.resetLayout();
            drv.Settle(2u);
            CHECK(app.isLeftSidebarOpen());
            CHECK(app.isBottomPanelOpen());
            CHECK(app.isRightSidebarOpen());

            // 22a. Drag/move Figures Preview into the Left dock area above Current Folder (3 panels on Left, Right empty)
            CHECK(app.dockLayout().DockPanel("figures", guikit::DockSide::Top, "filesystem", 0.35f));
            drv.Settle(2u);
            CHECK(app.isLeftSidebarOpen());
            CHECK(!app.isRightSidebarOpen());
            CHECK(app.isBottomPanelOpen());
            CHECK(app.dockLayout().IsPanelInEdgeRegion("figures", guikit::DockSide::Left, "scripts", "terminal"));
            CHECK(!app.dockLayout().HasEdgeRegion(guikit::DockSide::Right, "scripts", "terminal"));

            // 22b. Left sidebar toggle collapses ALL 3 panels on Left (figures + files + workspace) together, then restores them
            app.toggleLeftSidebar();
            drv.Settle(2u);
            CHECK(!app.isLeftSidebarOpen());
            CHECK(app.dockLayout().IsPanelCollapsed("figures"));
            CHECK(app.dockLayout().IsPanelCollapsed("filesystem"));
            CHECK(app.dockLayout().IsPanelCollapsed("workspace"));

            app.toggleLeftSidebar();
            drv.Settle(2u);
            CHECK(app.isLeftSidebarOpen());
            CHECK(!app.dockLayout().IsPanelCollapsed("figures"));
            CHECK(!app.dockLayout().IsPanelCollapsed("filesystem"));
            CHECK(!app.dockLayout().IsPanelCollapsed("workspace"));

            // 22c. Right sidebar toggle when Right is empty and Figures is open on Left -> opens transient Empty Edge Slot
            const keel::String saved_before_slot = app.captureSessionState().dock_layout;
            const keel::u64 persist_rev_before_slot = app.dockLayout().PersistentRevision();
            app.toggleRightSidebar();
            drv.Settle(2u);
            CHECK(app.isRightSidebarOpen());
            CHECK(app.dockLayout().HasEmptyEdgeSlot(guikit::DockSide::Right));
            CHECK(drv.Exists("Drag a panel here"));
            // Figures Preview stays untouched on the Left!
            CHECK(app.dockLayout().IsPanelInEdgeRegion("figures", guikit::DockSide::Left, "scripts", "terminal"));
            // Session serialization & PersistentRevision exclude transient empty edge slots
            CHECK(app.captureSessionState().dock_layout == saved_before_slot);
            CHECK(app.dockLayout().PersistentRevision() == persist_rev_before_slot);

            // Second click closes the empty Right slot cleanly without bumping PersistentRevision
            app.toggleRightSidebar();
            drv.Settle(2u);
            CHECK(!app.isRightSidebarOpen());
            CHECK(!app.dockLayout().HasEmptyEdgeSlot(guikit::DockSide::Right));
            CHECK(!drv.Exists("Drag a panel here"));
            CHECK(app.dockLayout().PersistentRevision() == persist_rev_before_slot);

            // 22d. Reopen empty Right slot, then dock Figures via editor compass Right -> stale slot auto-prunes on next frame!
            app.toggleRightSidebar();
            drv.Settle(2u);
            CHECK(app.dockLayout().HasEmptyEdgeSlot(guikit::DockSide::Right));
            const keel::u32 scripts_sub = app.dockLayout().FindGroupSubtree("scripts");
            CHECK(scripts_sub != guikit::kDockInvalidNode);
            CHECK(app.dockLayout().MovePanelToNode("figures", scripts_sub, guikit::DockSide::Right, 0.22f));
            drv.Settle(2u);
            CHECK(!app.dockLayout().HasEmptyEdgeSlot(guikit::DockSide::Right));
            CHECK(app.isRightSidebarOpen());
            CHECK(app.dockLayout().IsPanelInEdgeRegion("figures", guikit::DockSide::Right, "scripts", "terminal"));

            // View menu uses consistent "Toggle Bottom Panel" wording (now under Layout menu)
            CHECK(drv.Click("Layout"));
            drv.Settle(2u);
            CHECK(drv.Exists("Toggle Bottom Panel"));
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);

            // 22e. Move Command Window to Right -> Bottom becomes empty -> toggleBottomPanel opens/closes empty Bottom slot
            CHECK(app.dockLayout().DockPanel("terminal", guikit::DockSide::Bottom, "figures", 0.50f));
            drv.Settle(2u);
            CHECK(!app.isBottomPanelOpen());
            CHECK(app.isRightSidebarOpen());
            app.toggleBottomPanel();
            drv.Settle(2u);
            CHECK(app.isBottomPanelOpen());
            CHECK(app.dockLayout().HasEmptyEdgeSlot(guikit::DockSide::Bottom));
            CHECK(drv.Exists("Drag a panel here"));
            app.toggleBottomPanel();
            drv.Settle(2u);
            CHECK(!app.isBottomPanelOpen());
            CHECK(!app.dockLayout().HasEmptyEdgeSlot(guikit::DockSide::Bottom));

            // Restore clean default layout at end of test suite
            app.resetLayout();
            drv.Settle(2u);
        }

        // ── Test 23: Inspector Workspace Overview Page (`Workspace` breadcrumb click vs `>` chevron, Up/Back/Forward, Stats Sync & Esc) ──
        {
            keel::discard(app.session().eval("ws_page_mat = [10, 20; 30, 40]; ws_page_str = struct('k', 42);"));
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().isBusy()) return false;
                bool has_mat = false;
                bool has_str = false;
                const auto ws = app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "ws_page_mat") has_mat = true;
                    if (ws[i].name == "ws_page_str") has_str = true;
                }
                return has_mat && has_str;
            }));

            // 23a. Open Inspector on `ws_page_str`, then click the `Workspace` breadcrumb text -> navigates to Workspace page (NOT popup!)
            app.workspaceModal().openVariable("ws_page_str");
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "ws_page_str";
            }));
            CHECK(app.workspaceModal().isOpen());
            CHECK(!app.workspaceModal().view().isWorkspaceRoot());

            const guikit::Rect insp_title_r = drv.GetBounds("Inspector \xE2\x80\x94 ws_page_str");
            CHECK(insp_title_r.w > 1.0f);
            auto findInspWsCrumb = [&]() -> guikit::Rect {
                const keel::usize hits = drv.CountText("Workspace");
                for (keel::usize i = 0u; i < hits; ++i) {
                    const guikit::Rect cand = drv.GetBounds("Workspace", i);
                    if (cand.y > insp_title_r.Bottom() && cand.y < insp_title_r.Bottom() + 44.0f) {
                        return cand;
                    }
                }
                return {};
            };
            const guikit::Rect ws_crumb_r = findInspWsCrumb();
            CHECK(ws_crumb_r.w > 1.0f);

            drv.Click(ws_crumb_r.Center());
            drv.Settle(2u);
            CHECK(app.workspaceModal().isOpen());
            CHECK(app.workspaceModal().view().isWorkspaceRoot());
            CHECK(app.workspaceModal().activeDocument() == nullptr);
            CHECK(!drv.GetContext().GetOpenPopupId().IsValid());
            CHECK(app.workspaceModal().view().buildWindowTitle() == "NumKit Workspace");
            // Unified Workspace page toolbar + table are rendered inside the Inspector modal
            CHECK(drv.Exists("Columns"));
            CHECK(drv.Exists("Statistics"));
            CHECK(drv.ContainsText("Sort: Name"));
            CHECK(drv.Exists("ws_page_mat"));
            CHECK(drv.Exists("ws_page_str"));

            // 23b. Filter via `Filter variables...` on the Workspace page, then double-click `ws_page_mat` -> drills into `Workspace > ws_page_mat`
            {
                guikit::Rect filter_r{};
                const keel::usize f_hits = drv.CountText("Filter variables...");
                for (keel::usize i = f_hits; i > 0u; --i) {
                    const guikit::Rect cand = drv.GetBounds("Filter variables...", i - 1u);
                    if (cand.y > ws_crumb_r.Bottom() &&
                        cand.y < ws_crumb_r.Bottom() + 48.0f &&
                        cand.x > insp_title_r.x - 40.0f) {
                        filter_r = cand;
                        break;
                    }
                }
                CHECK(filter_r.w > 1.0f);
                drv.Click(filter_r.Center());
                drv.Settle(2u);
                drv.TypeText("zzz_nomatch");
                drv.Settle(2u);
                CHECK(drv.ContainsText("No matching variables"));
                CHECK(!drv.ContainsText("Workspace is empty"));
                // First Escape clears filter text and keeps focus; restoring ws_page match
                drv.PressKey(guikit::Key::Escape);
                drv.Settle(2u);
                CHECK(drv.Exists("ws_page_mat"));
                CHECK(drv.GetContext().WantsTextInput());
                drv.TypeText("ws_page");
                drv.Settle(2u);
                // Workspace page StatusBar immediately reflects filtered count (`2 of N variables`)
                CHECK(drv.ContainsText("2 of "));
                CHECK(!drv.ContainsText("Double-click or Enter to inspect"));
                // Release focus from the filter input before testing Escape / row navigation later
                drv.GetContext().ClearFocus();
                drv.Settle(1u);

                guikit::Rect mat_row_r{};
                const keel::usize hits = drv.CountText("ws_page_mat");
                for (keel::usize i = hits; i > 0u; --i) {
                    const guikit::Rect cand = drv.GetBounds("ws_page_mat", i - 1u);
                    if (cand.y > filter_r.Bottom() &&
                        cand.y < filter_r.Bottom() + 100.0f &&
                        cand.x > insp_title_r.x - 40.0f &&
                        cand.x < filter_r.Right()) {
                        mat_row_r = cand;
                        break;
                    }
                }
                CHECK(mat_row_r.w > 1.0f);
                drv.DoubleClick(mat_row_r.Center());
            }
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return !app.workspaceModal().view().isWorkspaceRoot() &&
                       doc && doc->has_data && doc->root.target == "ws_page_mat" &&
                       drv.Exists("40.0000");
            }));

            // 23c. Clicking `↑` (Parent level) from a root variable (`Workspace > ws_page_mat`) steps up to the `Workspace` page;
            //      then `←` (Back) returns to `ws_page_mat` and `→` (Forward) returns to `Workspace`!
            const keel::f32 insp_btn_h = drv.GetContext().GetTheme().GetMetrics(guikit::UiSize::Sm).defaultHeight;
            const guikit::Rect ws_crumb2 = findInspWsCrumb();
            CHECK(ws_crumb2.w > 1.0f);
            const keel::f32 insp_bar_left = ws_crumb2.x - 13.0f;
            const keel::f32 insp_up_cx = insp_bar_left - 4.0f - insp_btn_h * 0.5f;
            const keel::f32 insp_fwd_cx = insp_up_cx - 4.0f - insp_btn_h;
            const keel::f32 insp_back_cx = insp_fwd_cx - 4.0f - insp_btn_h;

            drv.Click({insp_up_cx, ws_crumb2.Center().y});
            drv.Settle(2u);
            CHECK(app.workspaceModal().isOpen());
            CHECK(app.workspaceModal().view().isWorkspaceRoot());

            drv.Click({insp_back_cx, ws_crumb2.Center().y});
            CHECK(pumpUntil(drv, app, [&]() {
                const InspectorDocument* doc = app.workspaceModal().activeDocument();
                return !app.workspaceModal().view().isWorkspaceRoot() &&
                       doc && doc->has_data && doc->root.target == "ws_page_mat";
            }));

            drv.Click({insp_fwd_cx, ws_crumb2.Center().y});
            drv.Settle(2u);
            CHECK(app.workspaceModal().isOpen());
            CHECK(app.workspaceModal().view().isWorkspaceRoot());

            // 23d. Clicking `>` chevron on the `Workspace` root page opens the quick variable dropdown menu
            const guikit::Rect ws_crumb3 = findInspWsCrumb();
            CHECK(ws_crumb3.w > 1.0f);
            drv.Click({ws_crumb3.Right() + 10.0f, ws_crumb3.Center().y});
            drv.Settle(2u);
            CHECK(drv.GetContext().GetOpenPopupId().IsValid());
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(!drv.GetContext().GetOpenPopupId().IsValid());
            // First Escape closed only the dropdown popup, keeping the Inspector Workspace modal open!
            CHECK(app.workspaceModal().isOpen());
            CHECK(app.workspaceModal().view().isWorkspaceRoot());

            // 23e. Live VarStatsScope sync: collapse Left sidebar so docked WorkspacePanel requests None,
            //      then toggle `Statistics` on the Inspector Workspace page -> EngineSession receives Full stats!
            app.toggleLeftSidebar();
            drv.Settle(2u);
            CHECK(!app.isLeftSidebarOpen());
            const keel::u32 saved_mask = app.workspaceModal().view().listColumnsMask();
            app.workspaceModal().view().setListColumnsMask(kDefaultInspectorListColMask);
            drv.Settle(2u);
            CHECK(app.session().workspaceStatsScope() == VarStatsScope::None);

            CHECK(drv.Click("Statistics"));
            CHECK(pumpUntil(drv, app, [&]() {
                if (app.session().workspaceStatsScope() == VarStatsScope::None) return false;
                const auto ws = app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "ws_page_mat" && ws[i].stats.has_basic) {
                        return keel::abs(ws[i].stats.min_val - 10.0) < 1e-9 &&
                               keel::abs(ws[i].stats.max_val - 40.0) < 1e-9;
                    }
                }
                return false;
            }));

            app.workspaceModal().view().setListColumnsMask(saved_mask);
            app.toggleLeftSidebar();
            drv.Settle(2u);
            CHECK(app.isLeftSidebarOpen());

            // 23f. Rename modal validation + Escape isolation inside Inspector Workspace:
            //      Right-click `ws_page_str` -> `Rename...` auto-focuses input, flags invalid identifier & collision,
            //      and pressing Escape dismisses only the Rename sub-modal (keeping Inspector Workspace open!).
            {
                guikit::Rect str_row_r{};
                const keel::usize hits = drv.CountText("ws_page_str");
                for (keel::usize i = hits; i > 0u; --i) {
                    const guikit::Rect cand = drv.GetBounds("ws_page_str", i - 1u);
                    if (cand.y > ws_crumb3.Bottom() + 36.0f && cand.x > insp_title_r.x - 40.0f) {
                        str_row_r = cand;
                        break;
                    }
                }
                CHECK(str_row_r.w > 1.0f);
                drv.RightClick(str_row_r.Center());
                drv.Settle(2u);
                CHECK(drv.Exists("Rename..."));
                CHECK(drv.Exists("Inspect"));
                CHECK(drv.Exists("Inspect in Separate Window"));
                CHECK(drv.Click("Rename..."));
                drv.Settle(2u);
                CHECK(app.workspaceModal().view().isModalBusy());
                // Input auto-focused with selectAllOnFocus -> typing replaces directly!
                drv.TypeText("123bad");
                drv.Settle(2u);
                CHECK(drv.ContainsText("Use a valid identifier"));
                drv.PressKey(guikit::Key::Enter);
                drv.Settle(2u);
                // Invalid identifier MUST NOT commit!
                CHECK(app.workspaceModal().view().isModalBusy());

                // First Escape blurs the focused Rename input; second Escape dismisses ONLY the Rename sub-modal!
                drv.PressKey(guikit::Key::Escape);
                drv.Settle(2u);
                if (app.workspaceModal().view().isModalBusy()) {
                    drv.PressKey(guikit::Key::Escape);
                    drv.Settle(2u);
                }
                CHECK(!app.workspaceModal().view().isModalBusy());
                CHECK(app.workspaceModal().isOpen());
                CHECK(app.workspaceModal().view().isWorkspaceRoot());
            }

            // 23g. Pressing Escape on the Workspace root page cleanly dismisses the Inspector modal
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(!app.workspaceModal().isOpen());
            CHECK(!app.workspaceModal().view().hasTarget());

            // 23h. Direct entry point: `Layout -> Open Workspace`, and cleaned IdeStatusBar shows only engine telemetry (no vars / backend)
            CHECK(drv.Click("Layout"));
            drv.Settle(2u);
            CHECK(drv.Exists("Open Workspace"));
            CHECK(drv.Click("Open Workspace"));
            drv.Settle(2u);
            CHECK(app.workspaceModal().isOpen());
            CHECK(app.workspaceModal().view().isWorkspaceRoot());
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(!app.workspaceModal().isOpen());

            CHECK(!drv.ContainsText(" vars ("));
            CHECK(!drv.ContainsText("TestDriver"));
            CHECK(drv.ContainsText("Engine: Idle | CPU:"));
            CHECK(app.session().telemetry().ram_bytes > 0ULL);
        }

        // ── Test 24: Compact Toolbar Window Launchers `| [Inspector] [Figure] [Files] |`, Empty Figure Modal & FilesPanel ──
        {
            // Close all figures so `session.figures()` is empty -> Figure icon button MUST stay visible & square (no layout jump!)
            keel::discard(app.session().eval("close all;"));
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() && app.session().figures().empty();
            }));
            drv.Settle(2u);

            const guikit::Id insp_id = app.toolbar().workspaceButtonId();
            const guikit::Id fig_id = app.toolbar().figuresButtonId();
            const guikit::Id files_id = app.toolbar().filesystemButtonId();
            const guikit::Id term_id = app.toolbar().terminalButtonId();
            const guikit::Id left_id = app.toolbar().leftSidebarButtonId();
            CHECK(insp_id.IsValid() && fig_id.IsValid() && files_id.IsValid() && term_id.IsValid() && left_id.IsValid());

            const guikit::Rect browse_r = drv.GetBounds(app.toolbar().workingDirBar().browseButtonId());
            const guikit::Rect insp_r = drv.GetBounds(insp_id);
            const guikit::Rect fig_r = drv.GetBounds(fig_id);
            const guikit::Rect files_r = drv.GetBounds(files_id);
            const guikit::Rect term_r = drv.GetBounds(term_id);
            const guikit::Rect left_r = drv.GetBounds(left_id);
            CHECK(browse_r.w > 1.0f && insp_r.w > 1.0f && fig_r.w > 1.0f && files_r.w > 1.0f && term_r.w > 1.0f && left_r.w > 1.0f);
            // Compact square buttons (`w == h`) ordered `[Browse] | [Figures] [Workspace] [Filesystem] [Terminal] | [LeftSidebar...]`
            CHECK(keel::abs(insp_r.w - insp_r.h) < 2.0f);
            CHECK(keel::abs(fig_r.w - fig_r.h) < 2.0f);
            CHECK(keel::abs(files_r.w - files_r.h) < 2.0f);
            CHECK(keel::abs(term_r.w - term_r.h) < 2.0f);
            CHECK(fig_r.x > browse_r.Right() + 4.0f);
            CHECK(insp_r.x > fig_r.Right());
            CHECK(files_r.x > insp_r.Right());
            CHECK(term_r.x > files_r.Right());
            CHECK(left_r.x > term_r.Right() + 4.0f);

            // 24a0. Clicking Terminal toolbar icon opens TerminalModal with auto-focused prompt & smart Escape
            drv.Click(term_r.Center());
            drv.Settle(2u);
            CHECK(app.terminalModal().isOpen());
            CHECK(drv.Exists("All"));
            CHECK(drv.Exists("Commands"));
            CHECK(drv.Exists("Problems"));
            CHECK(drv.Exists("Clear"));
            const guikit::Id tm_console_id = app.terminalModal().view().console().terminalId();
            CHECK(tm_console_id.IsValid() && drv.GetContext().IsFocused(tm_console_id));
            drv.TypeText("partial_cmd");
            drv.Settle(2u);
            CHECK(app.session().consoleBuffer().Input() == "partial_cmd");
            // First Escape clears non-empty prompt while keeping TerminalModal open
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(app.session().consoleBuffer().Input().empty());
            CHECK(app.terminalModal().isOpen());
            // Second Escape on empty prompt dismisses TerminalModal cleanly
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(!app.terminalModal().isOpen());

            // 24a. Clicking Inspector toolbar icon opens Workspace overview modal
            drv.Click(insp_r.Center());
            drv.Settle(2u);
            CHECK(app.workspaceModal().isOpen());
            CHECK(app.workspaceModal().view().isWorkspaceRoot());
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(!app.workspaceModal().isOpen());

            // 24b. Clicking Figure toolbar icon when no figures exist opens the empty Figure modal cleanly
            drv.Click(fig_r.Center());
            drv.Settle(2u);
            CHECK(app.figuresModal().isOpen());
            CHECK(drv.ContainsText("No open figures"));
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(!app.figuresModal().isOpen());

            // 24c. Collapse sidebars and click Files toolbar icon -> opens full-featured FilesPanel modal;
            //      creating a script inside FilesPanel opens it in Editor and auto-closes the Files modal!
            auto f_dir_res = keel::fs_create_temp_dir("nk_files_modal_");
            CHECK(f_dir_res.is_ok());
            if (f_dir_res.is_ok()) {
                const keel::String f_dir = keel::path_normalize(f_dir_res.value());
                const keel::String sample_m = keel::path_join(f_dir.as_ref(), "from_files_modal.m");
                const keel::String enter_m = keel::path_join(f_dir.as_ref(), "enter_from_files.m");
                CHECK(keel::fs_write_text(sample_m.as_ref(), "fm_val = 777;\n").is_ok());
                CHECK(keel::fs_write_text(enter_m.as_ref(), "ent_val = 888;\n").is_ok());
                keel::discard(app.session().setCwd(f_dir.as_ref()));
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::path_normalize(app.session().cwd()) == f_dir;
                }));

                app.toggleLeftSidebar();
                app.toggleRightSidebar();
                drv.Settle(2u);
                CHECK(!app.isLeftSidebarOpen() && !app.isRightSidebarOpen());

                drv.Click(drv.GetBounds(app.toolbar().filesystemButtonId()).Center());
                drv.Settle(3u);
                CHECK(app.filesystemModal().isOpen());
                CHECK(drv.Exists("Filesystem"));
                CHECK(drv.Exists("Date Modified"));
                CHECK(drv.Exists("Type"));
                CHECK(drv.Exists("Size"));
                CHECK(drv.ContainsText("Sort: Name"));
                CHECK(drv.ContainsText("Group: None"));
                CHECK(drv.Exists("from_files_modal.m"));
                CHECK(drv.Exists("enter_from_files.m"));
                CHECK(!drv.ContainsText("Double-click folder to enter, file to open"));

                // Double-clicking `from_files_modal.m` opens it in Editor and dismisses FilesPanel automatically
                const guikit::Rect file_row_r = drv.GetBounds("from_files_modal.m");
                CHECK(file_row_r.w > 1.0f);
                drv.DoubleClick(file_row_r.Center());
                drv.Settle(3u);
                CHECK(!app.filesystemModal().isOpen());
                CHECK(app.editorPanel().activeDocument() != nullptr &&
                      app.editorPanel().activeDocument()->title == "from_files_modal.m");

                // 24d. Reopen FilesPanel, single-click `enter_from_files.m` to select & focus TreeView,
                //      then press Enter -> opens `enter_from_files.m` and auto-closes FilesPanel!
                drv.Click(drv.GetBounds(app.toolbar().filesystemButtonId()).Center());
                drv.Settle(3u);
                CHECK(app.filesystemModal().isOpen());
                const guikit::Rect enter_row_r = drv.GetBounds("enter_from_files.m");
                CHECK(enter_row_r.w > 1.0f);
                drv.Click(enter_row_r.Center());
                drv.Settle(2u);
                drv.PressKey(guikit::Key::Enter);
                drv.Settle(3u);
                CHECK(!app.filesystemModal().isOpen());
                CHECK(app.editorPanel().activeDocument() != nullptr &&
                      app.editorPanel().activeDocument()->title == "enter_from_files.m");

                app.toggleLeftSidebar();
                app.toggleRightSidebar();
                drv.Settle(2u);
                keel::discard(keel::fs_remove_all(f_dir.as_ref()));
            }
        }

        // ── Test 25: VS Code-style Editor Tab Context Menu (`TabResponse()` on inactive tab, Close to Right/Saved/Others/All, Copy Path/Relative, Reveal & Set CWD) ──
        {
            auto t_dir_res = keel::fs_create_temp_dir("nk_tab_ctx_");
            CHECK(t_dir_res.is_ok());
            if (t_dir_res.is_ok()) {
                const keel::String t_dir = keel::path_normalize(t_dir_res.value());
                const keel::String sub_dir = keel::path_join(t_dir.as_ref(), "sub_pkg");
                CHECK(keel::fs_create_dir(sub_dir.as_ref()).is_ok());
                const keel::String path_a = keel::path_join(t_dir.as_ref(), "tab_a.m");
                const keel::String path_b = keel::path_join(sub_dir.as_ref(), "tab_b.m");
                const keel::String path_c = keel::path_join(t_dir.as_ref(), "tab_c.m");
                const keel::String path_d = keel::path_join(t_dir.as_ref(), "tab_d.m");
                CHECK(keel::fs_write_text(path_a.as_ref(), "a = 1;\n").is_ok());
                CHECK(keel::fs_write_text(path_b.as_ref(), "b = 2;\n").is_ok());
                CHECK(keel::fs_write_text(path_c.as_ref(), "c = 3;\n").is_ok());
                CHECK(keel::fs_write_text(path_d.as_ref(), "d = 4;\n").is_ok());

                keel::discard(app.session().setCwd(t_dir.as_ref()));
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::path_normalize(app.session().cwd()) == t_dir;
                }));

                // Close any leftover tabs first via Ctrl+W loop so our 4 tabs are in clean visual order
                for (keel::usize guard = 0u; guard < 32u && app.editorPanel().documentCount() > 0u; ++guard) {
                    drv.GetContext().OnKeyDown(guikit::Key::W, {.ctrl = true});
                    drv.StepFrame();
                    drv.GetContext().OnKeyUp(guikit::Key::W, {});
                    drv.Settle(2u);
                    if (app.isCloseConfirmOpen()) {
                        CHECK(drv.Click("Don't Save"));
                        drv.Settle(2u);
                    }
                }
                CHECK(app.editorPanel().documentCount() == 0u);

                CHECK(app.editorPanel().openFile(path_a.as_ref()));
                CHECK(app.editorPanel().openFile(path_b.as_ref()));
                CHECK(app.editorPanel().openFile(path_c.as_ref()));
                CHECK(app.editorPanel().openFile(path_d.as_ref()));
                drv.Settle(3u);
                CHECK(app.editorPanel().documentCount() == 4u);

                // Make `tab_d.m` dirty (`tab_d.m *`), then switch active tab back to `tab_a.m`!
                if (ScriptDocument* doc_d = app.editorPanel().activeDocument()) {
                    CHECK(doc_d->title == "tab_d.m");
                    doc_d->text_doc.Insert(0u, "% dirty\n");
                }
                CHECK(app.editorPanel().openFile(path_a.as_ref()));
                drv.Settle(3u);
                CHECK(app.editorPanel().activeDocument() != nullptr &&
                      app.editorPanel().activeDocument()->title == "tab_a.m");

                // 25a. Right-click INACTIVE tab `tab_b.m` -> active tab MUST remain `tab_a.m`!
                const guikit::Rect tab_b_r = drv.GetBounds("tab_b.m");
                CHECK(tab_b_r.w > 1.0f);
                drv.RightClick(tab_b_r.Center());
                drv.Settle(2u);
                CHECK(app.editorPanel().activeDocument() != nullptr &&
                      app.editorPanel().activeDocument()->title == "tab_a.m");
                CHECK(drv.Exists("Close"));
                CHECK(drv.Exists("Close Others"));
                CHECK(drv.Exists("Close to the Right"));
                CHECK(drv.Exists("Close Saved"));
                CHECK(drv.Exists("Close All"));
                CHECK(drv.Exists("Copy Path"));
                CHECK(drv.Exists("Copy Relative Path"));
                CHECK(drv.Exists("Copy Name"));
                CHECK(drv.Exists("Reveal in File Explorer"));
                CHECK(drv.Exists("Reveal in Filesystem"));
                CHECK(drv.Exists("Set Folder as Working Directory"));
                CHECK(!drv.Exists("Share"));
                CHECK(!drv.Exists("Add File to Chat"));

                // Copy Relative Path on inactive `sub_pkg/tab_b.m`
                drv.GetContext().SetClipboardText("");
                CHECK(drv.Click("Copy Relative Path"));
                drv.Settle(2u);
                {
                    keel::String expected_rel = keel::String::from("sub_pkg");
                    expected_rel.push_back(keel::fs_native_sep());
                    expected_rel.append("tab_b.m");
                    CHECK(drv.GetContext().GetClipboardText() == expected_rel);
                }
                CHECK(app.editorPanel().activeDocument()->title == "tab_a.m");

                // Copy Name on inactive `sub_pkg/tab_b.m`
                drv.RightClick(tab_b_r.Center());
                drv.Settle(2u);
                drv.GetContext().SetClipboardText("");
                CHECK(drv.Click("Copy Name"));
                drv.Settle(2u);
                CHECK(drv.GetContext().GetClipboardText() == "tab_b.m");
                CHECK(app.editorPanel().activeDocument()->title == "tab_a.m");

                // 25b. First click `tab_c.m` inside Current Folder so TreeView records a valid `selectedId`,
                //      then `Reveal in Current Folder` on `sub_pkg/tab_b.m` -> overrides selection & expands `sub_pkg`!
                {
                    const keel::i32 prev_sel = app.filesystemPanel().selectedRowIndex();
                    // Click the Current Folder row of `tab_c.m` (left sidebar x < 300)
                    for (keel::usize occ = 0u; occ < 4u; ++occ) {
                        const auto cr = drv.FindByText("tab_c.m", occ);
                        if (!cr.has_value()) break;
                        if (cr->x < 300.0f) {
                            drv.Click(cr->Center());
                            drv.Settle(2u);
                            break;
                        }
                    }
                    const keel::i32 clicked_sel = app.filesystemPanel().selectedRowIndex();
                    CHECK(clicked_sel >= 0 && clicked_sel != prev_sel);

                    drv.RightClick(drv.GetBounds("tab_b.m").Center());
                    drv.Settle(2u);
                    CHECK(drv.Click("Reveal in Filesystem"));
                    drv.Settle(3u);
                    CHECK(app.filesystemPanel().selectedRowIndex() >= 0);
                    CHECK(app.filesystemPanel().selectedRowIndex() != clicked_sel);
                    // `tab_b.m` now appears TWICE on screen: once in the editor tab bar and once inside expanded `sub_pkg`!
                    CHECK(drv.CountText("tab_b.m") >= 2u);
                }

                // Collapse Left sidebar and run `Reveal in Current Folder` again -> opens FilesPanel modal & reveals `tab_b.m`!
                app.toggleLeftSidebar();
                drv.Settle(2u);
                CHECK(!app.isLeftSidebarOpen());
                drv.RightClick(drv.GetBounds("tab_b.m").Center());
                drv.Settle(2u);
                CHECK(drv.Click("Reveal in Filesystem"));
                drv.Settle(3u);
                CHECK(app.filesystemModal().isOpen());
                CHECK(app.filesystemModal().tree().selectedRowIndex() >= 0);
                drv.PressKey(guikit::Key::Escape);
                drv.Settle(2u);
                CHECK(!app.filesystemModal().isOpen());
                app.toggleLeftSidebar();
                drv.Settle(2u);

                // 25b2. Double-clicking an already-open file in docked Filesystem switches tabs in BOTH orders
                //       (`docs[0]` <- active `docs[2]`, and `docs[2]` <- active `docs[0]`) and keeps editor focus!
                {
                    const ScriptDocument* doc_a = nullptr;
                    const ScriptDocument* doc_c = nullptr;
                    for (keel::usize i = 0u; i < app.editorPanel().documentCount(); ++i) {
                        const ScriptDocument* d = app.editorPanel().documents()[i].get();
                        if (d->title == "tab_a.m") doc_a = d;
                        if (d->title == "tab_c.m") doc_c = d;
                    }
                    CHECK(doc_a != nullptr && doc_c != nullptr);
                    // Wait for left sidebar expand animation to settle so Filesystem tree bounds are full size
                    drv.GetContext().AdvanceTime(0.4);
                    drv.Settle(4u);
                    const guikit::Rect fs_tb = app.filesystemPanel().treeBounds();
                    CHECK(fs_tb.w > 40.0f && fs_tb.h > 40.0f);
                    auto findInFsTree = [&](keel::StringRef name) -> guikit::Rect {
                        const keel::usize n = drv.CountText(name);
                        for (keel::usize i = 0u; i < n; ++i) {
                            const guikit::Rect r = drv.GetBounds(name, i);
                            if (fs_tb.Contains(r.Center())) {
                                return r;
                            }
                        }
                        return guikit::Rect{};
                    };

                    // Activate `tab_c.m` first, then double-click `tab_a.m` (lower index) in Filesystem
                    drv.Click(drv.GetBounds("tab_c.m").Center());
                    drv.Settle(2u);
                    CHECK(app.editorPanel().activeDocument()->title == "tab_c.m");
                    const guikit::Rect fs_a_r = findInFsTree("tab_a.m");
                    CHECK(fs_a_r.w > 1.0f);
                    drv.GetContext().AdvanceTime(0.6);
                    drv.DoubleClick(fs_a_r.Center());
                    drv.Settle(3u);
                    CHECK(app.editorPanel().activeDocument()->title == "tab_a.m");
                    CHECK(app.dockLayout().ActivePanelInGroup("scripts") == doc_a->dock_id.as_ref());
                    CHECK(drv.GetContext().IsFocusWithin(doc_a->editor_id));

                    // Opposite direction: double-click `tab_c.m` (higher index) in Filesystem
                    const guikit::Rect fs_c_r = findInFsTree("tab_c.m");
                    CHECK(fs_c_r.w > 1.0f);
                    drv.GetContext().AdvanceTime(0.6);
                    drv.DoubleClick(fs_c_r.Center());
                    drv.Settle(3u);
                    CHECK(app.editorPanel().activeDocument()->title == "tab_c.m");
                    CHECK(app.dockLayout().ActivePanelInGroup("scripts") == doc_c->dock_id.as_ref());
                    CHECK(drv.GetContext().IsFocusWithin(doc_c->editor_id));

                    // Restore `tab_a.m` as active tab before continuing
                    drv.Click(drv.GetBounds("tab_a.m").Center());
                    drv.Settle(2u);
                }

                // 25c. Reorder dirty `tab_d.m *` to index 0 (leftmost) in DockLayout, leaving visual order:
                //      `[tab_d.m *, tab_a.m, tab_b.m, tab_c.m]`.
                //      Right-click `tab_b.m` -> `Close to the Right` MUST close only `tab_c.m` (NOT `tab_d.m *`!)
                {
                    keel::String dock_d_id;
                    for (keel::usize i = 0u; i < app.editorPanel().documentCount(); ++i) {
                        if (app.editorPanel().documents()[i]->title == "tab_d.m") {
                            dock_d_id = app.editorPanel().documents()[i]->dock_id.clone();
                            break;
                        }
                    }
                    CHECK(!dock_d_id.empty());
                    const keel::u32 node_idx = app.dockLayout().FindPanelNode(dock_d_id.as_ref());
                    CHECK(node_idx != guikit::kDockInvalidNode);
                    CHECK(app.dockLayout().MovePanelToNode(dock_d_id.as_ref(), node_idx, guikit::DockSide::Center, 0.5f, 0u));
                    drv.Settle(2u);
                }
                drv.RightClick(drv.GetBounds("tab_b.m").Center());
                drv.Settle(2u);
                CHECK(drv.Click("Close to the Right"));
                drv.Settle(3u);
                CHECK(app.editorPanel().documentCount() == 3u);
                {
                    bool has_tab_c = false;
                    for (keel::usize i = 0u; i < app.editorPanel().documentCount(); ++i) {
                        if (app.editorPanel().documents()[i]->title == "tab_c.m") {
                            has_tab_c = true;
                        }
                    }
                    CHECK(!has_tab_c);
                }
                CHECK(drv.CountText("tab_c.m") == 1u); // only in Current Folder tree, closed from editor tabs
                CHECK(drv.Exists("tab_d.m *"));
                CHECK(drv.Exists("tab_a.m"));

                // 25d. `Set Folder as Working Directory` on `tab_b.m` switches engine CWD to `sub_pkg`
                //      AND reveals `tab_b.m` (row 1 right under `..`) once async CWD syncs!
                drv.RightClick(drv.GetBounds("tab_b.m").Center());
                drv.Settle(2u);
                CHECK(drv.Click("Set Folder as Working Directory"));
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::path_normalize(app.session().cwd()) == keel::path_normalize(sub_dir.as_ref());
                }));
                drv.Settle(2u);
                CHECK(app.filesystemPanel().selectedRowIndex() == 1);

                // Switching back to parent `t_dir` via `Set Folder as Working Directory` on `tab_a.m` (outside `sub_pkg`!)
                // defers reveal until `m_rootPath` updates to `t_dir`, then highlights `tab_a.m`!
                drv.RightClick(drv.GetBounds("tab_a.m").Center());
                drv.Settle(2u);
                CHECK(drv.Click("Set Folder as Working Directory"));
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::path_normalize(app.session().cwd()) == t_dir;
                }));
                drv.Settle(2u);
                CHECK(app.filesystemPanel().selectedRowIndex() >= 2);

                // 25e. `Close Saved` closes `tab_a.m` and `tab_b.m` while preserving dirty `tab_d.m *`!
                drv.RightClick(drv.GetBounds("tab_a.m").Center());
                drv.Settle(2u);
                CHECK(drv.Click("Close Saved"));
                drv.Settle(3u);
                CHECK(app.editorPanel().documentCount() == 1u);
                CHECK(app.editorPanel().activeDocument() != nullptr &&
                      app.editorPanel().activeDocument()->title == "tab_d.m");

                // 25f. Unsaved-changes confirmation modal (`Cancel`, `Don't Save`, and `Save` + `File -> Close Script`)
                CHECK(app.editorPanel().openFile(path_a.as_ref()));
                drv.Settle(2u);
                CHECK(app.editorPanel().documentCount() == 2u);

                // `Close Others` on `tab_a.m` targets dirty `tab_d.m *` -> opens confirmation modal; `Cancel` aborts close!
                drv.RightClick(drv.GetBounds("tab_a.m").Center());
                drv.Settle(2u);
                CHECK(drv.Click("Close Others"));
                drv.Settle(2u);
                CHECK(app.isCloseConfirmOpen());
                CHECK(drv.ContainsText("Save changes to 'tab_d.m'?"));
                CHECK(drv.Click("Cancel"));
                drv.Settle(2u);
                CHECK(!app.isCloseConfirmOpen());
                CHECK(app.editorPanel().documentCount() == 2u);

                // `Close Others` -> `Don't Save` discards in-memory edits without touching `path_d` on disk!
                drv.RightClick(drv.GetBounds("tab_a.m").Center());
                drv.Settle(2u);
                CHECK(drv.Click("Close Others"));
                drv.Settle(2u);
                CHECK(app.isCloseConfirmOpen());
                CHECK(drv.Click("Don't Save"));
                drv.Settle(2u);
                CHECK(!app.isCloseConfirmOpen());
                CHECK(app.editorPanel().documentCount() == 1u);
                CHECK(app.editorPanel().activeDocument()->title == "tab_a.m");
                {
                    auto disk_d = keel::fs_read_text(path_d.as_ref());
                    CHECK(disk_d.is_ok() && disk_d.value() == "d = 4;\n");
                }

                // Edit `tab_a.m`, invoke `File -> Close Script`, and click `Save` -> writes to disk AND closes tab!
                app.editorPanel().activeDocument()->text_doc.Insert(0u, "% saved_via_modal\n");
                drv.Settle(2u);
                CHECK(drv.Click("File"));
                drv.Settle(2u);
                CHECK(drv.Exists("Close All Scripts"));
                CHECK(drv.Click("Close Script"));
                drv.Settle(2u);
                CHECK(app.isCloseConfirmOpen());
                CHECK(drv.ContainsText("Save changes to 'tab_a.m'?"));
                CHECK(drv.Click("Save"));
                drv.Settle(2u);
                CHECK(!app.isCloseConfirmOpen());
                CHECK(app.editorPanel().documentCount() == 0u);
                {
                    auto disk_a = keel::fs_read_text(path_a.as_ref());
                    CHECK(disk_a.is_ok() && disk_a.value().as_ref().starts_with("% saved_via_modal\n"));
                }

                // Restore CWD away from temp dir before deleting temp dir
                keel::discard(app.session().setCwd(keel::path_dirname(t_dir.as_ref())));
                CHECK(pumpUntil(drv, app, [&]() {
                    return keel::path_normalize(app.session().cwd()) != t_dir;
                }));
                keel::discard(keel::fs_remove_all(t_dir.as_ref()));
            }
        }

        // ── 26. Dock `[□]` Expand Overrides & Hierarchical `Figures > Figure N > Subplot K` Navigation ──
        {
            app.resetLayout();
            app.filesystemModal().close();
            app.workspaceModal().close();
            app.figuresModal().close();
            drv.Settle(3u);
            CHECK(!app.dockLayout().HasExpandedPanel());

            // 26a. Double-clicking `Current Folder` tab header triggers `deferExpand` -> opens `FilesPanel` modal!
            const guikit::Rect cf_tab_r = drv.GetBounds("Filesystem");
            CHECK(cf_tab_r.w > 20.0f);
            drv.DoubleClick(cf_tab_r.Center());
            drv.Settle(2u);
            CHECK(app.filesystemModal().isOpen());
            CHECK(!app.dockLayout().HasExpandedPanel());
            app.filesystemModal().close();
            drv.Settle(2u);

            // 26b. Double-clicking `Workspace` tab header triggers `deferExpand` -> opens `Inspector` at `Workspace` root!
            const guikit::Rect ws_tab_r = drv.GetBounds("Workspace");
            CHECK(ws_tab_r.w > 20.0f);
            drv.DoubleClick(ws_tab_r.Center());
            drv.Settle(2u);
            CHECK(app.workspaceModal().isOpen());
            CHECK(app.workspaceModal().view().isWorkspaceRoot());
            CHECK(!app.dockLayout().HasExpandedPanel());
            app.workspaceModal().close();
            drv.Settle(2u);

            // 26b2. Double-clicking `Terminal` tab header triggers `deferExpand` -> opens `TerminalModal`!
            const guikit::Rect term_tab_r = drv.GetBounds("Terminal");
            CHECK(term_tab_r.w > 20.0f);
            drv.DoubleClick(term_tab_r.Center());
            drv.Settle(2u);
            CHECK(app.terminalModal().isOpen());
            CHECK(!app.dockLayout().HasExpandedPanel());
            app.terminalModal().close();
            drv.Settle(2u);

            // 26c. Create a 2-subplot figure + a single-axes figure, then expand `Figures Preview` via `[□]` button!
            keel::discard(app.session().eval(
                "close all;\n"
                "figure('Name', 'Dual Ultrasonic');\n"
                "subplot(1, 2, 1); plot(1:10, (1:10).^2); title('Direct Ray');\n"
                "subplot(1, 2, 2); plot(1:10, 10:-1:1); title('Backwall Leg');\n"
                "figure('Name', 'Single Spectrum'); plot(1:20, sin(1:20)); title('FFT');\n"
            ));
            CHECK(pumpUntil(drv, app, [&]() {
                return !app.session().isBusy() && app.session().figures().size() == 2u;
            }, 8000ULL));

            const guikit::Rect fp_tab_r = drv.GetBounds("Figures");
            CHECK(fp_tab_r.w > 20.0f);
            // Click the `[□]` expand button at the right end of `Figures Preview`'s tab bar (right sidebar edge)
            drv.Click({drv.Ui().GetLogicalViewport().x - 14.0f, fp_tab_r.Center().y});
            drv.Settle(3u);
            CHECK(app.figuresModal().isOpen());
            CHECK(app.figuresModal().view().isOverview());
            CHECK(!app.dockLayout().HasExpandedPanel());
            CHECK(drv.ContainsText("Filter figures...") || drv.Exists("Figures"));

            FiguresView& fig_v = app.figuresModal().view();
            CHECK(pumpUntil(drv, app, [&]() {
                return fig_v.gallery().CachedPreviewCount() >= 2u &&
                       drv.ContainsText("Figure 1: Dual Ultrasonic") &&
                       drv.ContainsText("Figure 2: Single Spectrum");
            }, 6000ULL));

            // 26d. Navigate via combined AddressBar expression `"1/2"` -> opens Figure 1 focused on Subplot 2 ('Backwall Leg')!
            CHECK(fig_v.navigateAddress(app.session(), "1/2"));
            CHECK(pumpUntil(drv, app, [&]() {
                return !fig_v.isOverview() &&
                       fig_v.hasFigure() &&
                       fig_v.figureData().fig_number == 1 &&
                       fig_v.figureData().axes.size() == 2u &&
                       fig_v.isSubplotFocused() &&
                       fig_v.layoutBoxes().size() == 2u;
            }, 6000ULL));
            drv.Settle(2u);

            // Verify ONLY the focused subplot occupies >60% of the modal canvas width, while the non-focused subplot box is empty!
            {
                keel::usize visible_boxes = 0u;
                keel::f32 focused_box_w = 0.0f;
                for (keel::usize bi = 0u; bi < fig_v.layoutBoxes().size(); ++bi) {
                    const guikit::plot::ResolvedAxesBox& b = fig_v.layoutBoxes()[bi];
                    if (b.plotRect.w >= 2.0f && b.plotRect.h >= 2.0f) {
                        ++visible_boxes;
                        CHECK(b.axesNodeId == fig_v.focusedAxesId());
                        focused_box_w = b.plotRect.w;
                    }
                }
                CHECK(visible_boxes == 1u);
                CHECK(focused_box_w > 500.0f);
                CHECK(fig_v.activeAxesId() == fig_v.focusedAxesId());
                CHECK(fig_v.buildWindowTitle().as_ref().contains("Subplot 2: Backwall Leg"));
                CHECK(drv.ContainsText("Subplot 2: Backwall Leg"));
                CHECK(!drv.Exists("All Subplots"));
            }

            // 26e. Pressing Escape while focused on a subplot steps back to all subplots WITHOUT closing the modal!
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(3u);
            CHECK(app.figuresModal().isOpen());
            CHECK(!fig_v.isOverview());
            CHECK(!fig_v.isSubplotFocused());
            {
                keel::usize visible_boxes = 0u;
                for (keel::usize bi = 0u; bi < fig_v.layoutBoxes().size(); ++bi) {
                    if (fig_v.layoutBoxes()[bi].plotRect.w >= 2.0f) {
                        ++visible_boxes;
                    }
                }
                CHECK(visible_boxes == 2u);
            }

            // 26e-bis. Hover subplot 1 (Default cursor + overlay highlight) & double-click to drill into Subplot 1, then return via breadcrumb!
            {
                CHECK(fig_v.layoutBoxes().size() == 2u);
                const guikit::plot::ResolvedAxesBox sp1_box = fig_v.layoutBoxes()[0u];
                const guikit::Vec2 sp1_center = sp1_box.plotRect.Center();
                drv.Ui().OnMouseMove(sp1_center);
                drv.Settle(2u);
                CHECK(fig_v.hoveredSubplotId() == sp1_box.axesNodeId);
                CHECK(drv.Ui().GetCursor() == guikit::CursorType::Default);
                CHECK(!drv.ContainsText("Subplot 1: Direct Ray (1/2)"));

                drv.DoubleClick(sp1_center);
                drv.Settle(3u);
                CHECK(fig_v.isSubplotFocused());
                CHECK(fig_v.focusedAxesId() == sp1_box.axesNodeId);
                CHECK(fig_v.activeAxesId() == sp1_box.axesNodeId);
                CHECK(fig_v.buildWindowTitle().as_ref().contains("Subplot 1: Direct Ray"));
                CHECK(drv.ContainsText("Subplot 1: Direct Ray"));

                const keel::usize fig_lbl_count = drv.CountText("Figure 1: Dual Ultrasonic");
                CHECK(fig_lbl_count >= 1u);
                CHECK(drv.Click("Figure 1: Dual Ultrasonic", fig_lbl_count - 1u));
                drv.Settle(2u);
                CHECK(app.figuresModal().isOpen());
                CHECK(!fig_v.isSubplotFocused());
            }

            // 26f. `Alt+Left` returns to focused Subplot 1, `Alt+Up` exits focus to all subplots, and second `Alt+Up` steps up to `Figures`!
            drv.Ui().OnKeyDown(guikit::Key::Left, guikit::KeyModifiers{.alt = true});
            drv.StepFrame();
            drv.Ui().OnKeyUp(guikit::Key::Left, guikit::KeyModifiers{.alt = true});
            drv.Settle(2u);
            CHECK(fig_v.isSubplotFocused());
            drv.Ui().OnKeyDown(guikit::Key::Up, guikit::KeyModifiers{.alt = true});
            drv.StepFrame();
            drv.Ui().OnKeyUp(guikit::Key::Up, guikit::KeyModifiers{.alt = true});
            drv.Settle(2u);
            CHECK(!fig_v.isSubplotFocused());

            drv.Ui().OnKeyDown(guikit::Key::Up, guikit::KeyModifiers{.alt = true});
            drv.StepFrame();
            drv.Ui().OnKeyUp(guikit::Key::Up, guikit::KeyModifiers{.alt = true});
            drv.Settle(2u);
            CHECK(fig_v.isOverview());
            CHECK(fig_v.canGoBack());

            // 26g. Focusing `"Filter figures..."` and pressing Escape clears text focus first; second Escape closes & resets state!
            app.figuresModal().setFullscreen(true);
            drv.Settle(2u);
            CHECK(drv.Click("Filter figures..."));
            drv.Settle(2u);
            CHECK(drv.Ui().WantsTextInput());
            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(app.figuresModal().isOpen());
            CHECK(!drv.Ui().WantsTextInput());

            drv.PressKey(guikit::Key::Escape);
            drv.Settle(2u);
            CHECK(!app.figuresModal().isOpen());
            CHECK(!app.figuresModal().isFullscreen());
            CHECK(!fig_v.canGoBack());
            CHECK(fig_v.gallery().CachedPreviewCount() >= 2u);
            app.figuresModal().openOverview();
            drv.Settle(1u);
            CHECK(app.figuresModal().isOpen());
            CHECK(fig_v.gallery().CachedPreviewCount() >= 2u);
            app.figuresModal().close();
            drv.Settle(2u);
            CHECK(!app.figuresModal().isOpen());

            // 26h. Fresh secondary EngineSession (like numkit_figures --fig <id>) preserves target figure before FigureListResp arrives!
            {
                const auto cur_figs = app.session().figures();
                CHECK(cur_figs.size() >= 2u);
                const keel::i32 target_fig2_id = (cur_figs.size() >= 2u) ? cur_figs[1u].node_id : -1;
                keel::String sec_ep;
                bool ep_done = false;
                bool ep_ok = false;
                keel::discard(app.session().requestClientEndpoint(
                    [&](keel::u32, bool ok, keel::StringRef ep, keel::StringRef) {
                        ep_ok = ok;
                        sec_ep = keel::String::from(ep);
                        ep_done = true;
                    }
                ));
                CHECK(pumpUntil(drv, app, [&]() { return ep_done; }));
                CHECK(ep_ok && !sec_ep.empty());

                EngineSession sec_session;
                CHECK(sec_session.connect(sec_ep.as_ref()).is_ok());
                CHECK(!sec_session.isFigureListReady());
                CHECK(sec_session.figures().empty());

                FiguresView sec_view;
                sec_view.openFigure(target_fig2_id, -1);

                guikit::TestDriver sec_drv({900.0f, 620.0f});
                sec_drv.Mount([&](guikit::Context& ui) {
                    FiguresViewOptions opts;
                    opts.show_title_bar = false;
                    opts.bind_to_window = false;
                    sec_view.render(ui, sec_session, opts);
                });
                // Render 3 frames BEFORE polling IPC -> must stay locked on target figure, never bounce to overview!
                sec_drv.Settle(3u);
                CHECK(!sec_view.isOverview());
                CHECK(sec_view.activeFigureId() == target_fig2_id);

                bool sec_loaded = false;
                for (keel::u32 step = 0u; step < 200u; ++step) {
                    sec_session.poll();
                    sec_drv.Settle(1u);
                    if (sec_session.isFigureListReady() && sec_view.figureData().ok) {
                        sec_loaded = true;
                        break;
                    }
                    keel::sleep_ms(10u);
                }
                CHECK(sec_loaded);
                CHECK(!sec_view.isOverview());
                CHECK(sec_view.activeFigureId() == target_fig2_id);
                sec_session.stop();
            }

            keel::discard(app.session().eval("close all;", true));
            keel::discard(app.session().requestFigureList());
            CHECK(pumpUntil(drv, app, [&]() {
                return app.session().figures().empty();
            }));
            drv.Settle(2u);
        }

        // ── 27. Standalone `FilesystemView`, Offline Navigation, `Files Mode`, and `IdeCompanion` IPC Hub ──
        {
            // 27a. `IdeSessionState` round-trips `filesystemMode = SeparateWindow` + `filesystem` settings
            //      AND transparently migrates legacy v1 JSON keys + dockLayout tokens (`files`->`filesystem`, `command`->`terminal`)
            {
                IdeSessionState s_in{};
                s_in.filesystem_mode = IdeSurfaceMode::SeparateWindow;
                s_in.terminal_mode = IdeSurfaceMode::SeparateWindow;
                s_in.filesystem_settings.show_date_modified = false;
                s_in.filesystem_settings.show_type = true;
                s_in.filesystem_settings.show_size = false;
                s_in.filesystem_settings.show_hidden_files = false;
                s_in.filesystem_settings.sort_key = FilesystemSortKey::Size;
                s_in.filesystem_settings.sort_ascending = false;
                s_in.filesystem_settings.group_mode = FilesystemGroupMode::Type;
                const keel::String json = serializeIdeSessionJson(s_in);
                IdeSessionState s_out{};
                CHECK(parseIdeSessionJson(json.as_ref(), s_out));
                CHECK(s_out.filesystem_mode == IdeSurfaceMode::SeparateWindow);
                CHECK(s_out.terminal_mode == IdeSurfaceMode::SeparateWindow);
                CHECK(!s_out.filesystem_settings.show_date_modified);
                CHECK(s_out.filesystem_settings.show_type);
                CHECK(!s_out.filesystem_settings.show_size);
                CHECK(!s_out.filesystem_settings.show_hidden_files);
                CHECK(s_out.filesystem_settings.sort_key == FilesystemSortKey::Size);
                CHECK(!s_out.filesystem_settings.sort_ascending);
                CHECK(s_out.filesystem_settings.group_mode == FilesystemGroupMode::Type);

                const char* legacy_json = R"json({
                    "consoleZoom": 1.35,
                    "view": {
                        "inspectMode": "SeparateWindow",
                        "figureMode": "ModalDialog",
                        "filesMode": "SeparateWindow",
                        "consoleAutoExecutePaste": true,
                        "showFiles": false,
                        "showWorkspace": true,
                        "showFigures": true,
                        "showCommand": false
                    },
                    "filesBrowser": {
                        "showDateModified": false,
                        "showType": true,
                        "showSize": false,
                        "showHiddenFiles": true,
                        "sortKey": "type",
                        "sortAscending": false,
                        "groupMode": "type"
                    },
                    "dockLayout": "H(0.22;V(0.55;T(0;files);T(0;workspace));V(0.70;T(0;doc_files,doc_1);T(0;command)))"
                })json";
                IdeSessionState leg{};
                CHECK(parseIdeSessionJson(legacy_json, leg));
                CHECK(keel::abs(leg.terminal_zoom - 1.35f) < 1e-4f);
                CHECK(leg.workspace_mode == IdeSurfaceMode::SeparateWindow);
                CHECK(leg.figures_mode == IdeSurfaceMode::ModalDialog);
                CHECK(leg.filesystem_mode == IdeSurfaceMode::SeparateWindow);
                CHECK(leg.terminal_auto_execute_paste);
                CHECK(!leg.show_filesystem);
                CHECK(leg.show_workspace);
                CHECK(leg.show_figures);
                CHECK(!leg.show_terminal);
                CHECK(!leg.filesystem_settings.show_date_modified);
                CHECK(leg.filesystem_settings.show_type);
                CHECK(!leg.filesystem_settings.show_size);
                CHECK(leg.filesystem_settings.show_hidden_files);
                CHECK(leg.filesystem_settings.sort_key == FilesystemSortKey::Type);
                CHECK(!leg.filesystem_settings.sort_ascending);
                CHECK(leg.filesystem_settings.group_mode == FilesystemGroupMode::Type);
                CHECK(leg.dock_layout.contains("T(0;filesystem)"));
                CHECK(leg.dock_layout.contains("T(0;terminal)"));
                CHECK(leg.dock_layout.contains("T(0;doc_files,doc_1)"));
                CHECK(!leg.dock_layout.contains("T(0;files)"));
                CHECK(!leg.dock_layout.contains("T(0;command)"));
            }

            auto comp_dir_res = keel::fs_create_temp_dir("nk_comp_files_");
            CHECK(comp_dir_res.is_ok());
            if (comp_dir_res.is_ok()) {
                const keel::String comp_dir = keel::path_normalize(comp_dir_res.value().as_ref());
                const keel::String sub_dir = keel::path_normalize(
                    keel::path_join(comp_dir.as_ref(), "sub_mod").as_ref()
                );
                keel::discard(keel::fs_create_dirs(sub_dir.as_ref()));
                const keel::String comp_script = keel::path_normalize(
                    keel::path_join(comp_dir.as_ref(), "from_companion.m").as_ref()
                );
                keel::discard(keel::fs_write_text(comp_script.as_ref(), "comp_ans = 777;\n"));

                // 27b. Standalone `FilesystemView` offline folder navigation (`..` & subfolder double-click without engine)
                {
                    EngineSession offline_sess;
                    offline_sess.setInitialCwd(comp_dir.as_ref());
                    FilesystemView standalone_fv;
                    guikit::TestDriver fdrv({960.0f, 620.0f});
                    fdrv.Mount([&](guikit::Context& ui) {
                        FilesystemViewOptions fv_opts;
                        fv_opts.show_title_bar = true;
                        fv_opts.bind_to_window = true;
                        fv_opts.show_disconnected_banner = false;
                        standalone_fv.render(ui, offline_sess, fv_opts);
                    }, 2u);
                    CHECK(fdrv.Exists("sub_mod"));
                    CHECK(fdrv.Exists("from_companion.m"));
                    CHECK(standalone_fv.buildWindowTitle(offline_sess).as_ref().contains(keel::path_basename(comp_dir.as_ref())));

                    // Double-click `sub_mod` folder while engine is disconnected -> navigates offline via `setInitialCwd`!
                    fdrv.DoubleClick(fdrv.GetBounds("sub_mod").Center());
                    fdrv.Settle(3u);
                    CHECK(keel::path_normalize(offline_sess.cwd()) == sub_dir);
                    CHECK(fdrv.Exists(".."));

                    // Double-click `..` parent row -> returns offline to `comp_dir`!
                    fdrv.DoubleClick(fdrv.GetBounds("..").Center());
                    fdrv.Settle(3u);
                    CHECK(keel::path_normalize(offline_sess.cwd()) == comp_dir);
                }

                // 27c. Connect `IdeCompanionClient` (`Files` role) to `IdeApp`'s `IdeCompanionServer`
                CHECK(app.companionServer().isRunning());
                CHECK(!app.companionServer().endpoint().empty());

                app.companionServer().notifyExpectingClient();
                IdeCompanionClient comp_client;
                CHECK(comp_client.connect(app.companionServer().endpoint(), IdeCompanionRole::Filesystem));

                bool got_sync = false;
                keel::String synced_engine_ep{};
                guikit::ThemePreset synced_theme = guikit::ThemePreset::Dark;
                keel::u32 focus_count = 0u;
                keel::f32 synced_ui_scale = 1.0f;
                keel::String revealed_path{};
                keel::u32 fs_mut_notifies = 0u;
                keel::Array<keel::String> synced_recent_dirs{};

                auto pollBoth = [&]() {
                    comp_client.poll(IdeCompanionClientCallbacks{
                        .on_sync_state = [&](const IdeCompanionSyncSnapshot& snap) {
                            got_sync = true;
                            synced_engine_ep = snap.engine_endpoint.clone();
                            synced_theme = snap.theme_preset;
                            synced_ui_scale = snap.ui_scale;
                        },
                        .on_theme_changed = [&](guikit::ThemePreset p) {
                            synced_theme = p;
                        },
                        .on_ui_scale_changed = [&](keel::f32 sc) {
                            synced_ui_scale = sc;
                        },
                        .on_fs_mutated = [&](keel::StringRef) {
                            ++fs_mut_notifies;
                        },
                        .on_reveal_file = [&](keel::StringRef fp, keel::StringRef) {
                            revealed_path = keel::path_normalize(fp);
                        },
                        .on_focus_window = [&]() {
                            ++focus_count;
                        },
                        .on_recent_dirs_changed = [&](keel::ArrayRef<keel::String> dirs) {
                            synced_recent_dirs.clear();
                            for (keel::usize i = 0u; i < dirs.size(); ++i) {
                                synced_recent_dirs.push_back(dirs[i].clone());
                            }
                        }
                    });
                };

                CHECK(pumpUntil(drv, app, [&]() {
                    pollBoth();
                    return got_sync && !synced_engine_ep.empty();
                }, 4000ULL));
                CHECK(app.companionServer().hasConnectedRole(IdeCompanionRole::Filesystem));

                // Live UI scale broadcast reaches connected companion window
                app.setUiScale(1.25f);
                CHECK(pumpUntil(drv, app, [&]() {
                    pollBoth();
                    return keel::abs(synced_ui_scale - 1.25f) < 0.001f;
                }, 3000ULL));
                app.setUiScale(1.0f);
                CHECK(pumpUntil(drv, app, [&]() {
                    pollBoth();
                    return keel::abs(synced_ui_scale - 1.0f) < 0.001f;
                }, 3000ULL));

                // 27d. `Files Mode = SeparateWindow` reuses connected `Files` companion (`FocusWindow` + `RevealFile`)
                app.setFilesystemMode(IdeSurfaceMode::SeparateWindow);
                app.openFilesystem(comp_script.as_ref(), comp_dir.as_ref());
                CHECK(!app.filesystemModal().isOpen());
                CHECK(pumpUntil(drv, app, [&]() {
                    pollBoth();
                    return focus_count >= 1u && revealed_path == comp_script;
                }, 3000ULL));

                // Live `CwdVisited` from companion updates `IdeApp`'s MRU history and broadcasts `RecentDirsChanged`!
                CHECK(comp_client.sendCwdVisited(sub_dir.as_ref()));
                CHECK(pumpUntil(drv, app, [&]() {
                    pollBoth();
                    const auto rec = app.toolbar().workingDirBar().recentDirectories();
                    return !rec.empty() && rec[0u] == sub_dir &&
                           !synced_recent_dirs.empty() && synced_recent_dirs[0u] == sub_dir;
                }, 3000ULL));

                // 27e. Companion `OpenFile` & `RunScript` open tab in `IdeApp` Editor and execute in live engine!
                CHECK(comp_client.sendOpenFile(comp_script.as_ref()));
                CHECK(pumpUntil(drv, app, [&]() {
                    return app.editorPanel().activeDocument() != nullptr &&
                           keel::path_normalize(app.editorPanel().activeDocument()->file_path.as_ref()) == comp_script;
                }, 4000ULL));

                CHECK(comp_client.sendRunScript(comp_script.as_ref()));
                CHECK(pumpUntil(drv, app, [&]() {
                    if (app.session().isBusy()) return false;
                    for (const WorkspaceVarEntry& v : app.session().workspace()) {
                        if (v.name == "comp_ans") return true;
                    }
                    return false;
                }, 6000ULL));

                // 27f. Symmetric single-window reuse for `Figure` and `Inspector` companions (`Navigate*` + `FocusWindow`)
                {
                    app.companionServer().notifyExpectingClient();
                    IdeCompanionClient fig_comp;
                    IdeCompanionClient insp_comp;
                    CHECK(fig_comp.connect(app.companionServer().endpoint(), IdeCompanionRole::Figures));
                    drv.StepFrame();
                    CHECK(insp_comp.connect(app.companionServer().endpoint(), IdeCompanionRole::Workspace));

                    bool fig_synced = false;
                    bool insp_synced = false;
                    keel::i32 nav_fig_id = -99;
                    keel::i32 nav_axes_id = -99;
                    bool nav_fig_overview = false;
                    keel::u32 fig_focuses = 0u;
                    keel::String nav_insp_var{};
                    keel::u32 insp_focuses = 0u;

                    auto pollFigInsp = [&]() {
                        fig_comp.poll(IdeCompanionClientCallbacks{
                            .on_sync_state = [&](const IdeCompanionSyncSnapshot&) { fig_synced = true; },
                            .on_focus_window = [&]() { ++fig_focuses; },
                            .on_navigate_figures = [&](keel::i32 fid, keel::i32 aid, bool ov) {
                                nav_fig_id = fid;
                                nav_axes_id = aid;
                                nav_fig_overview = ov;
                            }
                        });
                        insp_comp.poll(IdeCompanionClientCallbacks{
                            .on_sync_state = [&](const IdeCompanionSyncSnapshot&) { insp_synced = true; },
                            .on_focus_window = [&]() { ++insp_focuses; },
                            .on_navigate_workspace = [&](const InspectRoot& root, keel::StringRef) {
                                nav_insp_var = root.target.clone();
                            }
                        });
                    };

                    CHECK(pumpUntil(drv, app, [&]() {
                        pollFigInsp();
                        return fig_synced && insp_synced;
                    }, 3000ULL));

                    app.setFiguresMode(IdeSurfaceMode::SeparateWindow);
                    app.openFigures(2, 5);
                    CHECK(!app.figuresModal().isOpen());
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollFigInsp();
                        return fig_focuses >= 1u && nav_fig_id == 2 && nav_axes_id == 5 && !nav_fig_overview;
                    }, 3000ULL));

                    app.openFiguresOverview();
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollFigInsp();
                        return fig_focuses >= 2u && nav_fig_overview;
                    }, 3000ULL));

                    app.setWorkspaceMode(IdeSurfaceMode::SeparateWindow);
                    app.openWorkspace("comp_ans");
                    CHECK(!app.workspaceModal().isOpen());
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollFigInsp();
                        return insp_focuses >= 1u && nav_insp_var == "comp_ans";
                    }, 3000ULL));

                    fig_comp.disconnect();
                    insp_comp.disconnect();
                    app.setFiguresMode(IdeSurfaceMode::ModalDialog);
                    app.setWorkspaceMode(IdeSurfaceMode::ModalDialog);
                }

                // 27f2. `Terminal` companion: full snapshot sync, live delta stream, remote eval, syntax sync & focus reuse
                {
                    IdeCompanionClient term_comp;
                    CHECK(term_comp.connect(app.companionServer().endpoint(), IdeCompanionRole::Terminal));
                    guikit::ConsoleBuffer mirrored_buf;
                    bool got_term_reset = false;
                    keel::u32 term_resets = 0u;
                    keel::u32 term_deltas = 0u;
                    keel::u32 term_focuses = 0u;
                    keel::f32 synced_zoom = 0.0f;
                    guikit::SyntaxPreset synced_syntax = guikit::SyntaxPreset::Auto;

                    auto pollTerm = [&]() {
                        term_comp.poll(IdeCompanionClientCallbacks{
                            .on_syntax_changed = [&](guikit::SyntaxPreset sp) { synced_syntax = sp; },
                            .on_terminal_zoom_changed = [&](keel::f32 zm) {
                                synced_zoom = zm;
                                mirrored_buf.SetZoom(zm);
                            },
                            .on_terminal_sync = [&](const IdeCompanionTerminalSync& sync) {
                                applyTerminalSyncToBuffer(mirrored_buf, sync);
                                if (sync.full_reset) {
                                    got_term_reset = true;
                                    ++term_resets;
                                } else {
                                    ++term_deltas;
                                }
                            },
                            .on_focus_window = [&]() { ++term_focuses; }
                        });
                    };

                    CHECK(pumpUntil(drv, app, [&]() {
                        pollTerm();
                        return got_term_reset && app.companionServer().hasConnectedRole(IdeCompanionRole::Terminal);
                    }, 3000ULL));

                    keel::discard(app.session().eval("disp('live_delta_to_companion');"));
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollTerm();
                        return term_deltas >= 1u &&
                               mirrored_buf.ExportPlainText().contains("live_delta_to_companion");
                    }, 4000ULL));

                    CHECK(term_comp.sendTerminalEval("from_term_comp = 919;"));
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollTerm();
                        bool has_var = false;
                        const auto ws = app.session().workspace();
                        for (keel::usize wi = 0u; wi < ws.size(); ++wi) {
                            if (ws[wi].name == "from_term_comp" && ws[wi].preview == "919") {
                                has_var = true;
                            }
                        }
                        return has_var && mirrored_buf.ExportPlainText().contains("from_term_comp = 919;");
                    }, 4000ULL));

                    app.setSyntaxPreset(guikit::SyntaxPreset::Monokai);
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollTerm();
                        return synced_syntax == guikit::SyntaxPreset::Monokai;
                    }, 3000ULL));
                    app.setSyntaxPreset(guikit::SyntaxPreset::Auto);

                    // Two-way lightweight zoom sync (no full_reset on zoom, preserved across `clc`)
                    CHECK(term_comp.sendTerminalSetZoom(1.40f));
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollTerm();
                        return keel::abs(app.terminalPanel().terminalZoom() - 1.40f) < 0.01f;
                    }, 3000ULL));

                    const keel::u32 resets_before_clc = term_resets;
                    keel::discard(app.session().eval("clc;"));
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollTerm();
                        return term_resets > resets_before_clc &&
                               mirrored_buf.Empty() &&
                               keel::abs(mirrored_buf.Zoom() - 1.40f) < 0.01f;
                    }, 4000ULL));

                    const keel::u32 resets_before_zoom_back = term_resets;
                    app.terminalPanel().setTerminalZoom(1.0f);
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollTerm();
                        return keel::abs(synced_zoom - 1.0f) < 0.01f;
                    }, 3000ULL));
                    CHECK(term_resets == resets_before_zoom_back);

                    app.setTerminalMode(IdeSurfaceMode::SeparateWindow);
                    app.openTerminal();
                    CHECK(!app.terminalModal().isOpen());
                    CHECK(pumpUntil(drv, app, [&]() {
                        pollTerm();
                        return term_focuses >= 1u;
                    }, 3000ULL));

                    term_comp.disconnect();
                    app.setTerminalMode(IdeSurfaceMode::ModalDialog);
                }

                // 27g. Live `ThemeChanged` broadcast & `RequestRestartEngine` auto-reconnects companion to new engine endpoint!
                app.setThemePreset(guikit::ThemePreset::Nord);
                CHECK(pumpUntil(drv, app, [&]() {
                    pollBoth();
                    return synced_theme == guikit::ThemePreset::Nord;
                }, 3000ULL));
                app.setThemePreset(guikit::ThemePreset::Dark);

                const keel::String old_engine_ep = synced_engine_ep.clone();
                got_sync = false;
                CHECK(comp_client.sendRequestRestartEngine());
                CHECK(pumpUntil(drv, app, [&]() {
                    pollBoth();
                    return got_sync &&
                           app.session().isConnected() &&
                           !synced_engine_ep.empty() &&
                           synced_engine_ep != old_engine_ep;
                }, 8000ULL));

                comp_client.disconnect();
                app.setFilesystemMode(IdeSurfaceMode::ModalDialog);
                keel::discard(keel::fs_remove_all(comp_dir.as_ref()));
            }
        }

        app.session().stop();
    }

    // ── Scenario 28: WCAG surface luminance, SizeMode::Fit UTF-8 metrics & UTF-8 boundary truncation ──
    {
        // 28a. Theme gutter resolution is opaque, hue-faithful, and distinct across dark/light themes
        const guikit::UiTheme dark_th = guikit::UiTheme::Dark();
        const guikit::UiTheme light_th = guikit::UiTheme::Light();
        const guikit::Color dark_surf = dark_th.ResolveEditorSurface(dark_th.syntax);
        const guikit::Color dark_gut = dark_th.ResolveEditorGutter(dark_th.syntax);
        const guikit::Color light_surf = light_th.ResolveEditorSurface(light_th.syntax);
        const guikit::Color light_gut = light_th.ResolveEditorGutter(light_th.syntax);
        CHECK(dark_gut.a == 255u && light_gut.a == 255u);
        CHECK(dark_gut != dark_surf && light_gut != light_surf);
        CHECK(dark_surf.IsDarkSurface() && !light_surf.IsDarkSurface());

        // 28b. UTF-8 Cyrillic vs ASCII inline-field measurement (SizeMode::Fit & TextUtil) never 2x-inflates UTF-8 bytes
        guikit::NullCanvas null_canvas;
        const keel::StringRef ascii_8 = "Test1234";
        const keel::StringRef cyr_8 = "Тест1234"; // 8 codepoints, 12 UTF-8 bytes
        CHECK(keel::utf8_codepoint_count(ascii_8) == 8u);
        CHECK(keel::utf8_codepoint_count(cyr_8) == 8u);
        CHECK(cyr_8.size() == 12u);

        const keel::f32 w_ascii = guikit::TextUtil::MeasureStyledWidth(
            ascii_8, 12.0f, &null_canvas, guikit::FontStyle::Monospace
        );
        const keel::f32 w_cyr = guikit::TextUtil::MeasureStyledWidth(
            cyr_8, 12.0f, &null_canvas, guikit::FontStyle::Monospace
        );
        CHECK(keel::abs(w_ascii - w_cyr) < 0.5f);

        guikit::InputFieldOptions fit_opts{};
        fit_opts.size = guikit::UiSize::Xs;
        fit_opts.width = guikit::SizeMode::Fit;
        const guikit::Vec2 box_ascii = guikit::detail::InputField::Measure(
            ascii_8, fit_opts, guikit::UiSize::Xs, &null_canvas, dark_th
        );
        const guikit::Vec2 box_cyr = guikit::detail::InputField::Measure(
            cyr_8, fit_opts, guikit::UiSize::Xs, &null_canvas, dark_th
        );
        CHECK(keel::abs(box_ascii.x - box_cyr.x) < 0.5f);

        const guikit::Vec2 box_short = guikit::detail::InputField::Measure(
            "42", fit_opts, guikit::UiSize::Xs, &null_canvas, dark_th
        );
        CHECK(box_short.x >= 18.0f && box_short.x < 50.0f);

        // Light & dark matrix zebra stripes stay perceptually distinct from inputBackground
        const guikit::Color light_base = light_th.palette.inputBackground.WithAlpha(255u);
        const guikit::Color light_stripe = light_base.Darken(0.024f);
        CHECK(light_stripe != light_base && light_base.r - light_stripe.r >= 4);

        // 28e. IdeSessionState defaults to Minimap and JSON round-trip preserves both modes
        {
            IdeSessionState sb_default{};
            CHECK(sb_default.editor_scrollbar_mode == guikit::EditorScrollbarMode::Minimap);

            IdeSessionState sb_std{};
            sb_std.editor_scrollbar_mode = guikit::EditorScrollbarMode::Standard;
            const keel::String sb_std_json = serializeIdeSessionJson(sb_std);
            IdeSessionState sb_std_loaded{};
            CHECK(parseIdeSessionJson(sb_std_json.as_ref(), sb_std_loaded));
            CHECK(sb_std_loaded.editor_scrollbar_mode == guikit::EditorScrollbarMode::Standard);

            IdeSessionState sb_saved{};
            sb_saved.editor_scrollbar_mode = guikit::EditorScrollbarMode::Minimap;
            const keel::String sb_json = serializeIdeSessionJson(sb_saved);
            IdeSessionState sb_loaded{};
            CHECK(parseIdeSessionJson(sb_json.as_ref(), sb_loaded));
            CHECK(sb_loaded.editor_scrollbar_mode == guikit::EditorScrollbarMode::Minimap);
        }

        // 28c. UTF-8 boundary-safe preview truncation never splits a multi-byte Cyrillic codepoint
        const keel::StringRef long_utf8 = "Матрица_значений_длинной_строки_для_статус_бара_инспектора";
        const keel::usize cut = keel::utf8_clamp_boundary(long_utf8, 44u);
        CHECK(cut <= 44u && cut > 0u);
        CHECK(keel::utf8_validate(long_utf8.substr(0u, cut)));

        // 28d. Figure surface luminance & preview rendering on both light and dark figure backgrounds
        CHECK(guikit::plot::IsDarkFigureSurface(guikit::Color(15u, 23u, 42u, 255u)));
        CHECK(!guikit::plot::IsDarkFigureSurface(guikit::Color(255u, 255u, 255u, 255u)));
        const guikit::Color dark_fig_ink = guikit::plot::ResolveFigureInk(guikit::Color(15u, 23u, 42u, 255u));
        const guikit::Color light_fig_ink = guikit::plot::ResolveFigureInk(guikit::Color(255u, 255u, 255u, 255u));
        CHECK(!dark_fig_ink.IsDarkSurface());
        CHECK(light_fig_ink.IsDarkSurface());

        FigureViewResponse fig{};
        fig.ok = true;
        fig.fig_number = 1;
        fig.bg_color = WireRgb{15u, 23u, 42u};
        fig.super_title = keel::String::from("Кириллица и WCAG контраст");
        WireAxesData ax{};
        ax.node_id = 10;
        ax.visible = true;
        ax.x_lo = 0.0;
        ax.x_hi = 10.0;
        ax.y_lo = -1.0;
        ax.y_hi = 1.0;
        ax.title = keel::String::from("Сигнал");
        ax.xlabel = keel::String::from("Время, с");
        ax.ylabel = keel::String::from("Амплитуда");
        ax.legend_visible = true;
        WireLegendEntry le{};
        le.label = keel::String::from("Канал А");
        le.series_visible = true;
        ax.legend_entries.push_back(keel::move(le));
        fig.axes.push_back(keel::move(ax));

        null_canvas.Begin(480u, 320u);
        FiguresView::renderPreview(null_canvas, guikit::Rect(0.0f, 0.0f, 480.0f, 320.0f), fig);
        fig.bg_color = WireRgb{255u, 255u, 255u};
        FiguresView::renderPreview(null_canvas, guikit::Rect(0.0f, 0.0f, 480.0f, 320.0f), fig);
        null_canvas.End();
    }

    // ── Scenario 29: Go to Definition (F12, Context Menu, Ctrl+Click), Back/Forward, Built-in Toast ──
    {
        auto def_dir_res = keel::fs_create_temp_dir("nk_ide_gotodef_");
        CHECK(def_dir_res.is_ok());
        if (def_dir_res.is_ok()) {
            const keel::String def_dir = keel::path_normalize(def_dir_res.value().as_ref());
            const keel::String ext_path = keel::path_normalize(keel::path_join(def_dir.as_ref(), "ext_scale.m"));
            const keel::String main_path = keel::path_normalize(keel::path_join(def_dir.as_ref(), "main_nav.m"));
            CHECK(keel::fs_write_text(
                ext_path.as_ref(),
                "% Scale helper documentation line 1\n"
                "% Scale helper documentation line 2\n"
                "function out = ext_scale(v)\n"
                "    out = v * 3;\n"
                "end\n"
            ).is_ok());
            CHECK(keel::fs_write_text(
                main_path.as_ref(),
                "function res = main_nav(inp)\n"
                "    base_gain = 4;\n"
                "    cfg.factor = 7;\n"
                "    part_sum = local_add(base_gain, inp) + cfg.factor;\n"
                "    scaled_v = ext_scale(part_sum);\n"
                "    res = det([scaled_v 0; 0 1]) + ws_live_var;\n"
                "end\n"
                "\n"
                "function s = local_add(a, b)\n"
                "    s = a + b;\n"
                "end\n"
            ).is_ok());

            IdeApp def_app;
            CHECK(def_app.startEngine(numkit_exe.as_ref()));
            guikit::TestDriver def_drv({1360.0f, 840.0f});
            def_drv.Mount([&def_app](guikit::Context& ui) {
                def_app.render(ui, nullptr, "TestDriver");
            }, 2u);

            keel::discard(def_app.session().setCwd(def_dir.as_ref()));
            keel::discard(def_app.session().eval("ws_live_var = 123;", true));
            CHECK(pumpUntil(def_drv, def_app, [&]() {
                if (!def_app.session().isConnected() || !keel::fs_same_file(def_app.session().cwd(), def_dir.as_ref())) {
                    return false;
                }
                const auto ws = def_app.session().workspace();
                for (keel::usize wi = 0u; wi < ws.size(); ++wi) {
                    if (ws[wi].name == "ws_live_var") {
                        return true;
                    }
                }
                return false;
            }));

            CHECK(def_app.editorPanel().openFile(main_path.as_ref()));
            def_drv.Settle(3u);

            ScriptDocument* main_doc = def_app.editorPanel().activeDocument();
            CHECK(main_doc != nullptr && main_doc->title.as_ref() == "main_nav.m");
            if (main_doc != nullptr) {
                // 29a. F12 on local variable `base_gain` (line 4 -> line 2) and struct field `cfg.factor` (line 4 -> line 3)
                main_doc->controller.RequestFocus();
                main_doc->controller.NavigateTo(4u, 27u);
                def_drv.Settle(2u);
                CHECK(main_doc->cursor_line == 4u);
                def_drv.PressKey(guikit::Key::F12);
                CHECK(pumpUntil(def_drv, def_app, [&]() {
                    return def_app.editorPanel().activeDocument() == main_doc && main_doc->cursor_line == 2u;
                }, 4000ULL));

                main_doc->controller.NavigateTo(4u, 52u);
                def_drv.Settle(2u);
                def_drv.PressKey(guikit::Key::F12);
                CHECK(pumpUntil(def_drv, def_app, [&]() {
                    return def_app.editorPanel().activeDocument() == main_doc && main_doc->cursor_line == 3u;
                }, 4000ULL));

                // 29b. Right-click context menu "Go to Definition" on local subfunction `local_add` (line 4 -> line 9)
                const auto add_box = def_drv.FindContainingText("local_add");
                CHECK(add_box.has_value());
                if (add_box.has_value()) {
                    def_drv.RightClick(add_box->Center());
                    def_drv.Settle(2u);
                    CHECK(def_drv.Exists("Go to Definition"));
                    CHECK(def_drv.Click("Go to Definition"));
                    CHECK(pumpUntil(def_drv, def_app, [&]() {
                        return def_app.editorPanel().activeDocument() == main_doc && main_doc->cursor_line == 9u;
                    }, 4000ULL));
                }

                // 29c. Primary+Hover/Click on external `.m` function `ext_scale` (line 5 -> opens ext_scale.m at line 3)
                const auto ext_box = def_drv.FindByText("ext_scale");
                CHECK(ext_box.has_value());
                if (ext_box.has_value()) {
                    const guikit::KeyModifiers prim = guikit::KeyChord::Primary(guikit::Key::A).mods;
                    def_drv.Ui().SetKeyModifiers(prim);
                    def_drv.MoveTo(ext_box->Center());
                    def_drv.StepFrame();
                    CHECK(def_drv.Ui().GetCursor() == guikit::CursorType::Pointer);
                    def_drv.Ui().OnMouseDown(guikit::MouseButton::Left);
                    def_drv.StepFrame();
                    def_drv.Ui().OnMouseUp(guikit::MouseButton::Left);
                    def_drv.StepFrame();
                    def_drv.Ui().SetKeyModifiers({});
                    def_drv.StepFrame();

                    CHECK(pumpUntil(def_drv, def_app, [&]() {
                        const ScriptDocument* act = def_app.editorPanel().activeDocument();
                        return act != nullptr &&
                               act->title.as_ref() == "ext_scale.m" &&
                               act->cursor_line == 3u;
                    }, 4000ULL));
                }

                // 29d. Alt+Left -> main_nav.m line 5; Alt+Right -> ext_scale.m line 3;
                //      then MouseButton::Back / MouseButton::Forward while hovering editor!
                def_drv.PressKey(guikit::Key::Left, {.alt = true});
                def_drv.Settle(2u);
                CHECK(def_app.editorPanel().activeDocument() == main_doc);
                CHECK(main_doc->cursor_line == 5u);

                def_drv.PressKey(guikit::Key::Right, {.alt = true});
                def_drv.Settle(2u);
                {
                    const ScriptDocument* act = def_app.editorPanel().activeDocument();
                    CHECK(act != nullptr && act->title.as_ref() == "ext_scale.m");
                    if (act != nullptr) {
                        CHECK(act->cursor_line == 3u);
                    }
                }

                const auto out_box = def_drv.FindContainingText("out =");
                if (out_box.has_value()) {
                    def_drv.MoveTo(out_box->Center());
                    def_drv.StepFrame();
                    def_drv.Ui().OnMouseDown(guikit::MouseButton::Back);
                    def_drv.StepFrame();
                    def_drv.Ui().OnMouseUp(guikit::MouseButton::Back);
                    def_drv.Settle(2u);
                    CHECK(def_app.editorPanel().activeDocument() == main_doc);
                    CHECK(main_doc->cursor_line == 5u);

                    const auto res_box = def_drv.FindContainingText("base_gain");
                    if (res_box.has_value()) {
                        def_drv.MoveTo(res_box->Center());
                        def_drv.StepFrame();
                    }
                    def_drv.Ui().OnMouseDown(guikit::MouseButton::Forward);
                    def_drv.StepFrame();
                    def_drv.Ui().OnMouseUp(guikit::MouseButton::Forward);
                    def_drv.Settle(2u);
                    {
                        const ScriptDocument* act = def_app.editorPanel().activeDocument();
                        CHECK(act != nullptr && act->title.as_ref() == "ext_scale.m");
                    }
                }

                // 29e. Focus isolation: while Command Window has focus, Alt+Left must NOT navigate editor history!
                const auto cmd_prompt_box = def_drv.FindContainingText(">>");
                CHECK(cmd_prompt_box.has_value());
                if (cmd_prompt_box.has_value()) {
                    def_drv.Click(cmd_prompt_box->Center());
                    def_drv.Settle(2u);
                    CHECK(!def_app.editorPanel().hasEditorFocus(def_drv.GetContext()));
                    def_drv.PressKey(guikit::Key::Left, {.alt = true});
                    def_drv.Settle(2u);
                    const ScriptDocument* act = def_app.editorPanel().activeDocument();
                    CHECK(act != nullptr && act->title.as_ref() == "ext_scale.m");
                }

                // 29f. Built-in `det` & Workspace variable `ws_live_var`: Alt+Left back to main_nav.m -> Info Toasts
                if (ScriptDocument* cur_act = def_app.editorPanel().activeDocument()) {
                    cur_act->controller.RequestFocus();
                }
                def_drv.Settle(2u);
                def_drv.PressKey(guikit::Key::Left, {.alt = true});
                def_drv.Settle(2u);
                CHECK(def_app.editorPanel().activeDocument() == main_doc);

                guikit::ClearToasts(def_drv.GetContext());
                main_doc->controller.RequestFocus();
                main_doc->controller.NavigateTo(6u, 12u);
                def_drv.Settle(2u);
                def_drv.PressKey(guikit::Key::F12);
                CHECK(pumpUntil(def_drv, def_app, [&]() {
                    return guikit::GetActiveToastCount(def_drv.GetContext()) > 0u &&
                           def_drv.ContainsText("built-in function");
                }, 4000ULL));
                CHECK(def_app.editorPanel().activeDocument() == main_doc);

                guikit::ClearToasts(def_drv.GetContext());
                main_doc->controller.NavigateTo(6u, 40u);
                def_drv.Settle(2u);
                def_drv.PressKey(guikit::Key::F12);
                CHECK(pumpUntil(def_drv, def_app, [&]() {
                    return guikit::GetActiveToastCount(def_drv.GetContext()) > 0u &&
                           def_drv.ContainsText("workspace variable");
                }, 4000ULL));
                CHECK(def_app.editorPanel().activeDocument() == main_doc);
            }

            def_app.session().stop();
            keel::discard(keel::fs_remove_all(def_dir.as_ref()));
        }
    }

    // ── Scenario 30: Multi-Folder MATLAB Project Go-to-Def (Static addpath/genpath + Open Tabs) & Persisted Search Path ──
    {
        auto proj_root_res = keel::fs_create_temp_dir("nk_ide_proj_");
        auto other_cwd_res = keel::fs_create_temp_dir("nk_ide_othercwd_");
        CHECK(proj_root_res.is_ok() && other_cwd_res.is_ok());
        if (proj_root_res.is_ok() && other_cwd_res.is_ok()) {
            const keel::String proj_dir = keel::path_normalize(proj_root_res.value().as_ref());
            const keel::String other_dir = keel::path_normalize(other_cwd_res.value().as_ref());
            const keel::String proc_dir = keel::path_normalize(keel::path_join(proj_dir.as_ref(), "processing"));
            const keel::String chan_dir = keel::path_normalize(keel::path_join(proj_dir.as_ref(), "channel"));
            const keel::String util_dir = keel::path_normalize(keel::path_join(proj_dir.as_ref(), "utils"));
            CHECK(keel::fs_create_dirs(proc_dir.as_ref()).is_ok());
            CHECK(keel::fs_create_dirs(chan_dir.as_ref()).is_ok());
            CHECK(keel::fs_create_dirs(util_dir.as_ref()).is_ok());

            const keel::String sim_cfg_path = keel::path_normalize(keel::path_join(proj_dir.as_ref(), "sim_config.m"));
            CHECK(keel::fs_write_text(sim_cfg_path.as_ref(),
                "function cfg = sim_config()\n"
                "    cfg.W = 8;\n"
                "end\n"
            ).is_ok());

            const keel::String med_path = keel::path_normalize(keel::path_join(proc_dir.as_ref(), "median_compressor.m"));
            CHECK(keel::fs_write_text(med_path.as_ref(),
                "% Median compressor helper\n"
                "function y = median_compressor(x)\n"
                "    y = x + 1;\n"
                "end\n"
            ).is_ok());

            const keel::String alpha_path = keel::path_normalize(keel::path_join(util_dir.as_ref(), "alpha_effective.m"));
            CHECK(keel::fs_write_text(alpha_path.as_ref(),
                "function a = alpha_effective(f)\n"
                "    a = f * 0.5;\n"
                "end\n"
            ).is_ok());

            const keel::String roc_path = keel::path_normalize(keel::path_join(proj_dir.as_ref(), "test_roc_quick.m"));
            CHECK(keel::fs_write_text(roc_path.as_ref(),
                "sim_root = fileparts(mfilename('fullpath'));\n"
                "if isempty(sim_root), sim_root = pwd; end\n"
                "addpath(genpath(sim_root));\n"
                "y = median_compressor(10);\n"
            ).is_ok());

            const keel::String img_path = keel::path_normalize(keel::path_join(chan_dir.as_ref(), "image_source_method.m"));
            CHECK(keel::fs_write_text(img_path.as_ref(),
                "function TL = image_source_method(f)\n"
                "    c = sim_config();\n"
                "    TL = alpha_effective(f) * c.W;\n"
                "end\n"
            ).is_ok());

            // 30a. IdeSessionState JSON round-trip for `searchPaths`
            {
                IdeSessionState st{};
                st.search_paths.push_back(proj_dir.clone());
                st.search_paths.push_back(proc_dir.clone());
                const keel::String json_txt = serializeIdeSessionJson(st);
                IdeSessionState parsed{};
                CHECK(parseIdeSessionJson(json_txt.as_ref(), parsed));
                CHECK(parsed.search_paths.size() == 2u);
                if (parsed.search_paths.size() == 2u) {
                    CHECK(keel::fs_same_file(parsed.search_paths[0u].as_ref(), proj_dir.as_ref()));
                    CHECK(keel::fs_same_file(parsed.search_paths[1u].as_ref(), proc_dir.as_ref()));
                }
            }

            IdeApp sp_app;
            CHECK(sp_app.startEngine(numkit_exe.as_ref()));
            guikit::TestDriver sp_drv({1360.0f, 840.0f});
            sp_drv.Mount([&sp_app](guikit::Context& ui) {
                sp_app.render(ui, nullptr, "TestDriver");
            }, 2u);

            // Set CWD to a completely unrelated directory so only static addpath + open tabs can resolve!
            keel::discard(sp_app.session().setCwd(other_dir.as_ref()));
            CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                return sp_app.session().isConnected() && keel::fs_same_file(sp_app.session().cwd(), other_dir.as_ref());
            }));

            // 30b. Open test_roc_quick.m (unexecuted!) -> F12 on `median_compressor` -> jumps to processing/median_compressor.m
            CHECK(sp_app.editorPanel().openFile(roc_path.as_ref()));
            sp_drv.Settle(3u);
            ScriptDocument* roc_doc = sp_app.editorPanel().activeDocument();
            CHECK(roc_doc != nullptr && roc_doc->title.as_ref() == "test_roc_quick.m");
            if (roc_doc != nullptr) {
                roc_doc->controller.RequestFocus();
                roc_doc->controller.NavigateTo(4u, 8u);
                sp_drv.Settle(2u);
                sp_drv.PressKey(guikit::Key::F12);
                CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                    const ScriptDocument* act = sp_app.editorPanel().activeDocument();
                    return act != nullptr &&
                           keel::fs_same_file(act->file_path.as_ref(), med_path.as_ref()) &&
                           act->cursor_line == 2u;
                }, 4000ULL));
            }

            // 30c. Open channel/image_source_method.m (no addpath of its own) while test_roc_quick.m stays open:
            //      F12 on `alpha_effective` -> jumps across folders into utils/alpha_effective.m!
            CHECK(sp_app.editorPanel().openFile(img_path.as_ref()));
            sp_drv.Settle(3u);
            ScriptDocument* img_doc = sp_app.editorPanel().activeDocument();
            CHECK(img_doc != nullptr && img_doc->title.as_ref() == "image_source_method.m");
            if (img_doc != nullptr) {
                img_doc->controller.RequestFocus();
                img_doc->controller.NavigateTo(3u, 12u);
                sp_drv.Settle(2u);
                sp_drv.PressKey(guikit::Key::F12);
                CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                    const ScriptDocument* act = sp_app.editorPanel().activeDocument();
                    return act != nullptr &&
                           keel::fs_same_file(act->file_path.as_ref(), alpha_path.as_ref()) &&
                           act->cursor_line == 1u;
                }, 4000ULL));
            }

            // 30d. Add project subtree to persistent IDE Search Path -> survives Restart Engine -> Command Window eval succeeds!
            keel::discard(sp_app.session().addSearchPath(proj_dir.as_ref(), /*include_subfolders=*/true));
            CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                return sp_app.session().isDirOnSearchPath(proc_dir.as_ref());
            }, 4000ULL));

            CHECK(sp_app.startEngine(numkit_exe.as_ref()));
            CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                return sp_app.session().isConnected() && sp_app.session().isDirOnSearchPath(proc_dir.as_ref());
            }, 4000ULL));

            keel::discard(sp_app.session().eval("med_y = median_compressor(41);", false));
            CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                const auto ws = sp_app.session().workspace();
                for (keel::usize wi = 0u; wi < ws.size(); ++wi) {
                    if (ws[wi].name == "med_y") {
                        return ws[wi].preview == "42";
                    }
                }
                return false;
            }, 4000ULL));

            keel::discard(sp_app.session().removeSearchPath(proj_dir.as_ref(), /*include_subfolders=*/true));
            CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                return !sp_app.session().hasSubtreeOnSearchPath(proj_dir.as_ref());
            }, 4000ULL));

            // 30e. Function-file entry point (`function run_proj(x)`) resolves `median_compressor` via F12 without running
            {
                const keel::String fn_entry = keel::path_normalize(keel::path_join(proj_dir.as_ref(), "run_proj.m"));
                CHECK(keel::fs_write_text(fn_entry.as_ref(),
                    "function y = run_proj(x)\n"
                    "    r = fileparts(mfilename('fullpath'));\n"
                    "    addpath(genpath(r));\n"
                    "    y = median_compressor(x);\n"
                    "end\n"
                ).is_ok());

                CHECK(sp_app.editorPanel().openFile(fn_entry.as_ref()));
                sp_drv.Settle(3u);
                ScriptDocument* fn_doc = sp_app.editorPanel().activeDocument();
                CHECK(fn_doc != nullptr && fn_doc->title.as_ref() == "run_proj.m");
                if (fn_doc != nullptr) {
                    fn_doc->controller.RequestFocus();
                    fn_doc->controller.NavigateTo(4u, 10u);
                    sp_drv.Settle(2u);
                    sp_drv.PressKey(guikit::Key::F12);
                    CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                        const ScriptDocument* act = sp_app.editorPanel().activeDocument();
                        return act != nullptr &&
                               keel::fs_same_file(act->file_path.as_ref(), med_path.as_ref()) &&
                               act->cursor_line == 2u;
                    }, 4000ULL));
                }
            }

            // 30f. Companion `Files` window Search Path mutation syncs to IdeApp, engine, session JSON, and back
            {
                CHECK(sp_app.companionServer().isRunning());
                IdeCompanionClient comp_files;
                CHECK(comp_files.connect(sp_app.companionServer().endpoint(), IdeCompanionRole::Filesystem));

                bool got_init_sync = false;
                bool got_bcast_paths = false;
                keel::Array<keel::String> bcast_paths;
                auto pollCompanion = [&]() {
                    comp_files.poll(IdeCompanionClientCallbacks{
                        .on_sync_state = [&](const IdeCompanionSyncSnapshot&) {
                            got_init_sync = true;
                        },
                        .on_user_search_paths_changed = [&](keel::ArrayRef<keel::String> paths) {
                            got_bcast_paths = true;
                            bcast_paths.clear();
                            for (keel::usize pi = 0u; pi < paths.size(); ++pi) {
                                bcast_paths.push_back(paths[pi].clone());
                            }
                        }
                    });
                };

                CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                    pollCompanion();
                    return got_init_sync;
                }, 4000ULL));

                CHECK(comp_files.sendMutateSearchPath(proj_dir.as_ref(), /*is_add=*/true, /*include_subfolders=*/true));
                CHECK(pumpUntil(sp_drv, sp_app, [&]() {
                    pollCompanion();
                    return sp_app.session().isDirOnSearchPath(proc_dir.as_ref()) && got_bcast_paths;
                }, 4000ULL));

                const IdeSessionState saved = sp_app.captureSessionState(nullptr);
                bool persisted_proc = false;
                for (keel::usize pi = 0u; pi < saved.search_paths.size(); ++pi) {
                    if (keel::fs_same_file(proc_dir.as_ref(), saved.search_paths[pi].as_ref())) {
                        persisted_proc = true;
                    }
                }
                CHECK(persisted_proc);

                bool client_saw_proc = false;
                for (keel::usize pi = 0u; pi < bcast_paths.size(); ++pi) {
                    if (keel::fs_same_file(proc_dir.as_ref(), bcast_paths[pi].as_ref())) {
                        client_saw_proc = true;
                    }
                }
                CHECK(client_saw_proc);
                comp_files.disconnect();
            }

            sp_app.session().stop();
            keel::discard(keel::fs_remove_all(proj_dir.as_ref()));
            keel::discard(keel::fs_remove_all(other_dir.as_ref()));
        }

        // ── Test 31: Multi-window `cwd` sync (`cd ..`, `SetCwdReq`, non-clobbering connect) & seamless auto-`cd` on script run ──
        {
            // 31a. Unit checks for `EngineSession::resolveScriptRunDirectory`
            CHECK(EngineSession::resolveScriptRunDirectory("C:/proj/sub/lesson8.m") == "C:/proj/sub");
            CHECK(EngineSession::resolveScriptRunDirectory("C:/proj/+pkg1/+pkg2/fn.m") == "C:/proj");
            CHECK(EngineSession::resolveScriptRunDirectory("C:/proj/@MyClass/method.m") == "C:/proj");
            CHECK(EngineSession::resolveScriptRunDirectory("C:/proj/+pkg/private/helper.m") == "C:/proj");

            // 31b. `IdeSessionState` JSON round-trip for `changeFolderOnRun`
            {
                IdeSessionState def_st{};
                CHECK(def_st.change_folder_on_run);
                def_st.change_folder_on_run = false;
                const keel::String json_txt = serializeIdeSessionJson(def_st);
                IdeSessionState parsed{};
                CHECK(parseIdeSessionJson(json_txt.as_ref(), parsed));
                CHECK(!parsed.change_folder_on_run);
            }

            auto parent_res = keel::fs_create_temp_dir("nk_ide_cwd_sync_");
            auto stale_res = keel::fs_create_temp_dir("nk_ide_cwd_stale_");
            CHECK(parent_res.is_ok());
            CHECK(stale_res.is_ok());
            if (parent_res.is_ok() && stale_res.is_ok()) {
                const keel::String parent_dir = keel::path_normalize(parent_res.value());
                const keel::String stale_dir = keel::path_normalize(stale_res.value());
                const keel::String sub_dir = keel::path_normalize(keel::path_join(parent_dir.as_ref(), "sub4"));
                CHECK(keel::fs_create_dirs(sub_dir.as_ref()).is_ok());

                const keel::String sample_path = keel::path_join(sub_dir.as_ref(), "sample.txt");
                const keel::String load_script = keel::path_join(sub_dir.as_ref(), "load_rel.m");
                const keel::String pwd_script = keel::path_join(sub_dir.as_ref(), "check_pwd_no_cd.m");
                CHECK(keel::fs_write_text(sample_path.as_ref(), "hello_from_sub4").is_ok());
                CHECK(keel::fs_write_text(
                    load_script.as_ref(),
                    "fid = fopen('sample.txt', 'r');\n"
                    "loaded_txt = fgetl(fid);\n"
                    "fclose(fid);\n"
                ).is_ok());
                CHECK(keel::fs_write_text(
                    pwd_script.as_ref(),
                    "cur_p = pwd;\n"
                ).is_ok());

                IdeApp cwd_app;
                CHECK(cwd_app.startEngine(numkit_exe.as_ref()));
                guikit::TestDriver cwd_drv({1360.0f, 840.0f});
                cwd_drv.Mount([&cwd_app](guikit::Context& ui) {
                    cwd_app.render(ui, nullptr, "TestDriver");
                }, 2u);

                // Seed live engine cwd at `sub_dir`
                keel::discard(cwd_app.session().setCwd(sub_dir.as_ref()));
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() {
                    return cwd_app.session().isConnected() &&
                           keel::fs_same_file(cwd_app.session().cwd(), sub_dir.as_ref());
                }));

                // Resolve multi-client endpoint and attach auxiliary `EngineSession` pre-seeded with `stale_dir`
                bool ep_done = false;
                bool ep_ok = false;
                keel::String client_ep;
                keel::discard(cwd_app.session().requestClientEndpoint(
                    [&](keel::u32, bool ok, keel::StringRef ep, keel::StringRef) {
                        ep_done = true;
                        ep_ok = ok;
                        client_ep = keel::String::from(ep);
                    }
                ));
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() { return ep_done; }));
                CHECK(ep_ok);

                EngineSession aux_term_sess;
                aux_term_sess.setInitialCwd(stale_dir.as_ref());
                CHECK(aux_term_sess.connect(client_ep.as_ref()).is_ok());

                IdeCompanionClient term_comp;
                keel::String comp_cwd;
                CHECK(term_comp.connect(cwd_app.companionServer().endpoint(), IdeCompanionRole::Terminal));
                auto pollAll = [&]() {
                    aux_term_sess.poll();
                    term_comp.poll(IdeCompanionClientCallbacks{
                        .on_sync_state = [&](const IdeCompanionSyncSnapshot& snap) {
                            if (!snap.cwd.empty()) {
                                comp_cwd = snap.cwd.clone();
                            }
                        },
                        .on_cwd_changed = [&](keel::StringRef dir) {
                            comp_cwd = keel::String::from(dir);
                        }
                    });
                };

                // `connect()` MUST NOT overwrite live engine cwd with `stale_dir`; instead it adopts `sub_dir`!
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() {
                    pollAll();
                    return keel::fs_same_file(aux_term_sess.cwd(), sub_dir.as_ref()) &&
                           keel::fs_same_file(comp_cwd.as_ref(), sub_dir.as_ref());
                }, 4000ULL));
                CHECK(keel::fs_same_file(cwd_app.session().cwd(), sub_dir.as_ref()));

                // 31c. Open TerminalModal (verify shared WorkingDirBar is displayed) and run `cd ..` from companion
                cwd_app.terminalModal().open();
                cwd_drv.Settle(2u);
                CHECK(cwd_app.terminalModal().isOpen());
                CHECK(cwd_drv.Exists("sub4"));

                CHECK(term_comp.sendTerminalEval("cd .."));
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() {
                    pollAll();
                    return !cwd_app.session().isBusy() &&
                           keel::fs_same_file(cwd_app.session().cwd(), parent_dir.as_ref()) &&
                           keel::fs_same_file(aux_term_sess.cwd(), parent_dir.as_ref()) &&
                           keel::fs_same_file(comp_cwd.as_ref(), parent_dir.as_ref()) &&
                           keel::fs_same_file(cwd_app.toolbar().workingDirBar().currentPath(), parent_dir.as_ref());
                }, 5000ULL));
                cwd_app.terminalModal().close();
                cwd_drv.Settle(2u);

                // 31d. `SetCwdReq` from secondary client updates `IdeApp` and companion `comp_cwd`
                keel::discard(aux_term_sess.setCwd(sub_dir.as_ref()));
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() {
                    pollAll();
                    return keel::fs_same_file(cwd_app.session().cwd(), sub_dir.as_ref()) &&
                           keel::fs_same_file(aux_term_sess.cwd(), sub_dir.as_ref()) &&
                           keel::fs_same_file(comp_cwd.as_ref(), sub_dir.as_ref());
                }, 5000ULL));

                // 31e. Switch back to `parent_dir`, open `sub4/load_rel.m`, and run -> seamless auto-`cd` loads `sample.txt`!
                keel::discard(cwd_app.session().setCwd(parent_dir.as_ref()));
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() {
                    pollAll();
                    return keel::fs_same_file(cwd_app.session().cwd(), parent_dir.as_ref());
                }, 4000ULL));

                CHECK(cwd_app.editorPanel().openFile(load_script.as_ref()));
                cwd_drv.Settle(2u);
                const keel::u64 err_rev0 = cwd_app.session().evalErrorRevision();
                cwd_app.editorPanel().runActiveScript(cwd_app.session(), false);
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() {
                    pollAll();
                    if (cwd_app.session().isBusy() || cwd_app.session().evalErrorRevision() == err_rev0) {
                        return false;
                    }
                    return keel::fs_same_file(cwd_app.session().cwd(), sub_dir.as_ref()) &&
                           keel::fs_same_file(aux_term_sess.cwd(), sub_dir.as_ref());
                }, 6000ULL));
                CHECK(cwd_app.session().lastEvalResponse().ok);
                bool found_loaded_txt = false;
                for (const WorkspaceVarEntry& v : cwd_app.session().workspace()) {
                    if (v.name == "loaded_txt" && v.preview.contains("hello_from_sub4")) {
                        found_loaded_txt = true;
                    }
                }
                CHECK(found_loaded_txt);
                CHECK(cwd_app.toolbar().workingDirBar().canGoBack());

                // 31f. With `Change Folder on Script Run` disabled, running `sub4/check_pwd_no_cd.m` keeps `cwd` at `parent_dir`
                keel::discard(cwd_app.session().setCwd(parent_dir.as_ref()));
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() {
                    pollAll();
                    return keel::fs_same_file(cwd_app.session().cwd(), parent_dir.as_ref());
                }, 4000ULL));

                cwd_app.setChangeFolderOnRun(false);
                CHECK(!cwd_app.changeFolderOnRun());
                CHECK(cwd_app.editorPanel().openFile(pwd_script.as_ref()));
                cwd_drv.Settle(2u);
                const keel::u64 err_rev1 = cwd_app.session().evalErrorRevision();
                cwd_app.editorPanel().runActiveScript(cwd_app.session(), false);
                CHECK(pumpUntil(cwd_drv, cwd_app, [&]() {
                    pollAll();
                    return !cwd_app.session().isBusy() && cwd_app.session().evalErrorRevision() > err_rev1;
                }, 6000ULL));
                CHECK(cwd_app.session().lastEvalResponse().ok);
                CHECK(keel::fs_same_file(cwd_app.session().cwd(), parent_dir.as_ref()));

                term_comp.disconnect();
                aux_term_sess.stop();
                cwd_app.session().stop();
                keel::discard(keel::fs_remove_all(parent_dir.as_ref()));
                keel::discard(keel::fs_remove_all(stale_dir.as_ref()));
            }
        }
    }

    // ── Test 32: Cleaned IdeStatusBar Live Engine Telemetry & GPU Format Contract ──
    {
        // 32a. Isolated IdeApp + live out-of-process ~450 ms CPU-heavy eval displays Busy + peak CPU > 0%,
        //      settles back to Idle | CPU: 0.0%, and shows Engine: Disconnected + Restart Engine after stop().
        {
            IdeApp tel_app;
            CHECK(tel_app.startEngine(numkit_exe.as_ref()));
            guikit::TestDriver tel_drv({1360.0f, 840.0f});
            tel_drv.Mount([&tel_app](guikit::Context& ui) {
                tel_app.render(ui, nullptr);
            }, 2u);

            CHECK(pumpUntil(tel_drv, tel_app, [&]() {
                return tel_app.session().isConnected() &&
                       tel_app.session().telemetry().ram_bytes > 0ULL &&
                       tel_drv.ContainsText("Engine: Idle | CPU: 0.0% | RAM:");
            }, 5000ULL));

            bool saw_busy_status = false;
            keel::f32 peak_cpu = 0.0f;
            keel::discard(tel_app.session().eval("tic_s32 = tic; while toc(tic_s32) < 0.45; [~, ~, ~] = svd(magic(90)); end"));
            const keel::u64 busy_deadline = keel::monotonic_ms() + 10000ULL;
            while (keel::monotonic_ms() < busy_deadline) {
                tel_app.session().poll();
                tel_drv.StepFrame();
                if (tel_drv.ContainsText("Engine: Busy")) {
                    saw_busy_status = true;
                }
                if (tel_app.session().telemetry().cpu_percent > peak_cpu) {
                    peak_cpu = tel_app.session().telemetry().cpu_percent;
                }
                if (!tel_app.session().isBusy() && tel_app.session().telemetry().cpu_percent == 0.0f && peak_cpu > 0.0f) {
                    break;
                }
                keel::sleep_ms(10ULL);
            }
            CHECK(saw_busy_status);
            CHECK(peak_cpu > 0.0f);
            CHECK(pumpUntil(tel_drv, tel_app, [&]() {
                return !tel_app.session().isBusy() &&
                       tel_app.session().telemetry().cpu_percent == 0.0f &&
                       tel_app.session().telemetry().ram_bytes > 0ULL &&
                       tel_drv.ContainsText("Engine: Idle | CPU: 0.0% | RAM:") &&
                       !tel_drv.ContainsText("GPU:");
            }, 4000ULL));

            tel_app.session().stop();
            tel_drv.Settle(2u);
            CHECK(tel_drv.ContainsText("Engine: Disconnected"));
            CHECK(tel_drv.Exists("Restart Engine"));
        }

        // 32b. In-memory IPC pair injecting `has_gpu = true` renders exact GPU segment in IdeStatusBar
        {
            keel::ipc::ChannelOptions opts{};
            opts.magic = kIdeMagic;
            auto pair = keel::ipc::IpcChannel::create_pair(opts);
            CHECK(pair.is_ok());
            if (pair.is_ok()) {
                EngineSession gpu_sess;
                IdeStatusBar gpu_bar;
                gpu_sess.attachChannel(keel::move(pair.value().first));
                EngineTelemetryEvent fake_tel;
                fake_tel.cpu_percent = 62.5f;
                fake_tel.ram_bytes = 512ULL * 1024ULL * 1024ULL;
                fake_tel.has_gpu = true;
                fake_tel.gpu_percent = 73.4f;
                auto f = encode_engine_telemetry_evt(fake_tel);
                CHECK(f.is_ok());
                if (f.is_ok()) {
                    CHECK(pair.value().second.send(f.value()).is_ok());
                }
                gpu_sess.poll();
                guikit::TestDriver gpu_drv({1280.0f, 120.0f});
                gpu_drv.Mount([&](guikit::Context& ui) {
                    gpu_bar.render(ui, gpu_sess, nullptr);
                }, 2u);
                CHECK(gpu_drv.ContainsText("Engine: Idle | CPU: 62.5% | GPU: 73.4% | RAM: 512.0 MB"));
                gpu_sess.stop();
            }
        }

        // 32c. Unified companion status bars (Terminal, Filesystem, Workspace, Figures):
        //      no redundant path or static hint clutter; standalone `window_metrics_text` renders cleanly on the right.
        {
            const keel::StringRef kFakeMetrics = "60 FPS | CPU: 0.42 ms (0.3%) | GPU: 0.80 ms (5% budget) | RAM: 32.1 MB";
            const keel::StringRef kFakeCwd = "C:/Synthetic/UniqueCwdPath";

            EngineSession stub_sess;
            stub_sess.syncCwdLocal(kFakeCwd);
            stub_sess.consoleBuffer().AppendOutput("out line 1");
            stub_sess.consoleBuffer().AppendCommand(">> ", "x = 1;");

            // TerminalView: cwd omitted, filtered line count shown, zoom badge resets to 100%, metrics rendered
            {
                TerminalView tv;
                tv.setFilterMode(TerminalFilterMode::ProblemsOnly);
                tv.console().setTerminalZoom(1.5f);
                stub_sess.consoleBuffer().SetZoom(1.5f);
                guikit::TestDriver tv_drv({1280.0f, 360.0f});
                tv_drv.Mount([&](guikit::Context& ui) {
                    TerminalViewOptions vopts;
                    vopts.show_title_bar = false;
                    vopts.show_working_dir_bar = false;
                    vopts.window_metrics_text = kFakeMetrics;
                    tv.render(ui, stub_sess, vopts);
                }, 2u);
                CHECK(!tv_drv.ContainsText(kFakeCwd));
                CHECK(tv_drv.ContainsText("0 of 2 lines"));
                CHECK(tv_drv.ContainsText("150%"));
                CHECK(tv_drv.ContainsText(kFakeMetrics));
                stub_sess.consoleBuffer().AppendWarning("warn 1");
                tv_drv.Settle(2u);
                CHECK(tv_drv.ContainsText("1 of 3 lines"));
                CHECK(tv_drv.Click("150%"));
                tv_drv.Settle(2u);
                CHECK(keel::abs(tv.console().terminalZoom() - 1.0f) < 0.01f);
                CHECK(!tv_drv.ContainsText("150%"));
            }

            // FilesystemView: static hint removed, metrics rendered
            {
                FilesystemView fv;
                guikit::TestDriver fv_drv({1280.0f, 360.0f});
                fv_drv.Mount([&](guikit::Context& ui) {
                    FilesystemViewOptions vopts;
                    vopts.show_title_bar = false;
                    vopts.window_metrics_text = kFakeMetrics;
                    fv.render(ui, stub_sess, vopts);
                }, 2u);
                CHECK(!fv_drv.ContainsText("Double-click folder to enter, file to open"));
                CHECK(fv_drv.ContainsText(kFakeMetrics));
            }

            // InspectorView (root table): static hint removed, metrics rendered
            {
                InspectorView wv;
                wv.openWorkspace();
                guikit::TestDriver wv_drv({1280.0f, 360.0f});
                wv_drv.Mount([&](guikit::Context& ui) {
                    InspectorViewOptions vopts;
                    vopts.show_title_bar = false;
                    vopts.window_metrics_text = kFakeMetrics;
                    wv.render(ui, stub_sess, vopts);
                }, 2u);
                CHECK(!wv_drv.ContainsText("Double-click or Enter to inspect"));
                CHECK(wv_drv.ContainsText("Disconnected"));
                CHECK(wv_drv.ContainsText(kFakeMetrics));
            }

            // FiguresView (gallery overview & empty figure): static hint removed, metrics rendered
            {
                FiguresView figv;
                figv.openOverview();
                guikit::TestDriver fig_drv({1280.0f, 360.0f});
                fig_drv.Mount([&](guikit::Context& ui) {
                    FiguresViewOptions vopts;
                    vopts.show_title_bar = false;
                    vopts.window_metrics_text = kFakeMetrics;
                    figv.render(ui, stub_sess, vopts);
                }, 2u);
                CHECK(!fig_drv.ContainsText("Click card to inspect figure"));
                CHECK(!fig_drv.ContainsText("Wheel: Zoom"));
                CHECK(fig_drv.ContainsText("Disconnected"));
                CHECK(fig_drv.ContainsText("0 figures"));
                CHECK(fig_drv.ContainsText(kFakeMetrics));

                figv.openFigure(1, -1);
                fig_drv.Settle(2u);
                CHECK(fig_drv.ContainsText(kFakeMetrics));
            }
        }
    }

    // ── Test 33: Reactive Companion IPC Wakeup & Optimistic Terminal Echo Reconciliation ──
    {
        auto countSubstr = [](keel::StringRef hay, keel::StringRef needle) -> keel::usize {
            if (needle.empty()) return 0u;
            keel::usize count = 0u;
            keel::usize pos = 0u;
            while (pos + needle.size() <= hay.size()) {
                const keel::usize hit = hay.substr(pos).find(needle);
                if (hit == keel::kInvalidIndex) break;
                ++count;
                pos += hit + needle.size();
            }
            return count;
        };

        IdeApp eco_app;
        CHECK(eco_app.startEngine(numkit_exe.as_ref()));
        keel::Atomic<keel::u32> server_wakes{0u};
        eco_app.companionServer().setWakeCallback([&server_wakes]() {
            server_wakes.fetch_add(1u, keel::MemoryOrder::AcqRel);
        });

        guikit::TestDriver eco_drv({1360.0f, 840.0f});
        eco_drv.Mount([&eco_app](guikit::Context& ui) {
            eco_app.render(ui, nullptr);
        }, 2u);

        CHECK(pumpUntil(eco_drv, eco_app, [&]() {
            return eco_app.session().isConnected() && eco_app.companionServer().isRunning();
        }, 5000ULL));

        bool ep_done = false;
        bool ep_ok = false;
        keel::String client_ep;
        keel::discard(eco_app.session().requestClientEndpoint(
            [&](keel::u32, bool ok, keel::StringRef ep, keel::StringRef) {
                ep_done = true;
                ep_ok = ok;
                client_ep = keel::String::from(ep);
            }
        ));
        CHECK(pumpUntil(eco_drv, eco_app, [&]() { return ep_done; }, 5000ULL));
        CHECK(ep_ok);

        EngineSession aux_sess;
        CHECK(aux_sess.connect(client_ep.as_ref()).is_ok());

        IdeCompanionClient term_comp;
        IdeCompanionTerminalEchoTracker echo_tracker;
        keel::Atomic<keel::u32> client_wakes{0u};
        bool got_reset = false;

        aux_sess.setTerminalReplDelegates(
            [&](keel::StringRef code, keel::usize echoed_lines) {
                if (!term_comp.isConnected()) {
                    echo_tracker.reset();
                    return false;
                }
                const bool was_awaiting_resync = echo_tracker.isAwaitingResync();
                if (!was_awaiting_resync) {
                    echo_tracker.recordLocalSubmit(aux_sess.consoleBuffer(), code, echoed_lines);
                }
                if (!term_comp.sendTerminalEval(code)) {
                    echo_tracker.reset();
                    return false;
                }
                if (was_awaiting_resync) {
                    const keel::u32 seq = echo_tracker.issueResyncSeq();
                    keel::discard(term_comp.sendTerminalRequestResync(seq));
                } else if (echo_tracker.hasPendingEval()) {
                    aux_sess.setExternalExecState(/*busy=*/true, aux_sess.isDebugPaused());
                }
                return true;
            },
            [&term_comp]() {
                return term_comp.sendTerminalInterrupt();
            },
            [&]() {
                echo_tracker.reset();
                return term_comp.sendTerminalClear();
            }
        );

        CHECK(term_comp.connect(
            eco_app.companionServer().endpoint(),
            IdeCompanionRole::Terminal,
            [&client_wakes]() {
                client_wakes.fetch_add(1u, keel::MemoryOrder::AcqRel);
            }
        ));

        auto pollTermComp = [&]() {
            aux_sess.poll();
            term_comp.poll(IdeCompanionClientCallbacks{
                .on_terminal_sync = [&](const IdeCompanionTerminalSync& sync) {
                    const bool need_resync = applyTerminalSyncToBuffer(
                        aux_sess.consoleBuffer(),
                        sync,
                        &echo_tracker
                    );
                    if (need_resync) {
                        keel::discard(term_comp.sendTerminalRequestResync(echo_tracker.targetResyncSeq()));
                    }
                    if (sync.full_reset) {
                        got_reset = true;
                    }
                    const bool eff_busy = sync.busy ||
                                          echo_tracker.hasPendingEval() ||
                                          echo_tracker.isAwaitingResync();
                    aux_sess.setExternalExecState(eff_busy, sync.debug_paused);
                }
            });
        };

        CHECK(pumpUntil(eco_drv, eco_app, [&]() {
            pollTermComp();
            return got_reset &&
                   aux_sess.isConnected() &&
                   eco_app.companionServer().hasConnectedRole(IdeCompanionRole::Terminal);
        }, 4000ULL));

        CHECK(server_wakes.load(keel::MemoryOrder::Acquire) >= 1u);
        CHECK(client_wakes.load(keel::MemoryOrder::Acquire) >= 1u);

        TerminalView comp_tv;
        aux_sess.consoleBuffer().RequestFocus();
        guikit::TestDriver comp_drv({960.0f, 420.0f});
        comp_drv.Mount([&](guikit::Context& ui) {
            TerminalViewOptions vopts;
            vopts.show_title_bar = false;
            vopts.show_working_dir_bar = false;
            comp_tv.render(ui, aux_sess, vopts);
        }, 2u);

        // 33a. Single-line optimistic echo appears immediately on submit frame BEFORE IdeApp polls IPC
        {
            const keel::StringRef cmd = "disp('opt_echo_ok')";
            aux_sess.consoleBuffer().RequestFocus();
            aux_sess.consoleBuffer().SetInput(cmd, cmd.size());
            comp_drv.StepFrame();
            comp_drv.PressKey(guikit::Key::Enter);
            comp_drv.StepFrame();

            // Zero-frame latency: command is ALREADY echoed and busy BEFORE IdeApp polls!
            CHECK(aux_sess.consoleBuffer().ExportPlainText().contains(">> disp('opt_echo_ok')"));
            CHECK(aux_sess.isBusy());
            CHECK(echo_tracker.hasPendingEcho());
            CHECK(echo_tracker.hasPendingEval());

            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                pollTermComp();
                const keel::String txt = aux_sess.consoleBuffer().ExportPlainText();
                return !aux_sess.isBusy() &&
                       !echo_tracker.hasPendingEcho() &&
                       txt.contains("opt_echo_ok");
            }, 5000ULL));

            const keel::String final_txt = aux_sess.consoleBuffer().ExportPlainText();
            CHECK(countSubstr(final_txt.as_ref(), ">> disp('opt_echo_ok')") == 1u);
            CHECK(final_txt == eco_app.session().consoleBuffer().ExportPlainText());

            keel::usize hist_hits = 0u;
            const auto hist = aux_sess.consoleBuffer().History();
            for (keel::usize hi = 0u; hi < hist.size(); ++hi) {
                if (hist[hi] == cmd) ++hist_hits;
            }
            CHECK(hist_hits == 1u);
        }

        // 33b. Multi-line optimistic command reconciles cleanly with zero duplicates
        {
            const keel::StringRef ml_cmd = "a_ml = 10;\nb_ml = a_ml + 5;\ndisp(b_ml)";
            aux_sess.consoleBuffer().RequestFocus();
            aux_sess.consoleBuffer().SetInput(ml_cmd, ml_cmd.size());
            comp_drv.StepFrame();
            comp_drv.PressKey(guikit::Key::Enter);
            comp_drv.StepFrame();
            CHECK(aux_sess.consoleBuffer().ExportPlainText().contains("a_ml = 10;"));
            CHECK(aux_sess.consoleBuffer().ExportPlainText().contains("b_ml = a_ml + 5;"));
            CHECK(aux_sess.isBusy());

            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                pollTermComp();
                return !aux_sess.isBusy() &&
                       !echo_tracker.hasPendingEcho() &&
                       aux_sess.consoleBuffer().ExportPlainText().contains("15");
            }, 5000ULL));

            const keel::String final_txt = aux_sess.consoleBuffer().ExportPlainText();
            CHECK(countSubstr(final_txt.as_ref(), "a_ml = 10;") == 1u);
            CHECK(countSubstr(final_txt.as_ref(), "b_ml = a_ml + 5;") == 1u);
            CHECK(countSubstr(final_txt.as_ref(), "disp(b_ml)") == 1u);
            CHECK(final_txt == eco_app.session().consoleBuffer().ExportPlainText());
        }

        // 33c. Blank-line submit echoes `>> ` once in both buffers without adding blank history entries
        {
            const keel::usize lines_before = aux_sess.consoleBuffer().LineCount();
            const keel::usize hist_before = aux_sess.consoleBuffer().History().size();
            aux_sess.consoleBuffer().RequestFocus();
            aux_sess.consoleBuffer().SetInput("", 0u);
            comp_drv.StepFrame();
            comp_drv.PressKey(guikit::Key::Enter);
            comp_drv.StepFrame();
            CHECK(aux_sess.consoleBuffer().LineCount() == lines_before + 1u);
            CHECK(!aux_sess.isBusy());

            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                pollTermComp();
                return !echo_tracker.hasPendingEcho() &&
                       eco_app.session().consoleBuffer().LineCount() == lines_before + 1u;
            }, 3000ULL));

            CHECK(aux_sess.consoleBuffer().LineCount() == lines_before + 1u);
            CHECK(aux_sess.consoleBuffer().History().size() == hist_before);
            CHECK(aux_sess.consoleBuffer().ExportPlainText() ==
                  eco_app.session().consoleBuffer().ExportPlainText());
        }

        // 33d. Interleaved race recovery: IdeApp appends unsynced output before companion's TerminalEval arrives
        {
            eco_app.session().consoleBuffer().AppendOutput("before_race");
            const keel::StringRef race_cmd = "disp('after_race')";
            aux_sess.consoleBuffer().RequestFocus();
            aux_sess.consoleBuffer().SetInput(race_cmd, race_cmd.size());
            comp_drv.StepFrame();
            comp_drv.PressKey(guikit::Key::Enter);
            comp_drv.StepFrame();
            CHECK(aux_sess.consoleBuffer().ExportPlainText().contains(">> disp('after_race')"));

            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                pollTermComp();
                return !aux_sess.isBusy() &&
                       !echo_tracker.hasPendingEcho() &&
                       !echo_tracker.isAwaitingResync() &&
                       aux_sess.consoleBuffer().ExportPlainText().contains("after_race");
            }, 5000ULL));

            const keel::String comp_txt = aux_sess.consoleBuffer().ExportPlainText();
            const keel::String ide_txt = eco_app.session().consoleBuffer().ExportPlainText();
            CHECK(comp_txt == ide_txt);
            CHECK(countSubstr(comp_txt.as_ref(), "before_race") == 1u);
            CHECK(countSubstr(comp_txt.as_ref(), ">> disp('after_race')") == 1u);
            const keel::usize pos_before = comp_txt.find("before_race");
            const keel::usize pos_cmd = comp_txt.find(">> disp('after_race')");
            const keel::usize pos_after = comp_txt.find("after_race", pos_cmd + 21u);
            CHECK(pos_before != keel::kInvalidIndex && pos_cmd != keel::kInvalidIndex && pos_after != keel::kInvalidIndex);
            CHECK(pos_before < pos_cmd && pos_cmd < pos_after);
        }

        // 33e. Multi-command burst during an active resync window waits for final acked_resync_seq
        {
            eco_app.session().consoleBuffer().AppendOutput("before_burst");
            const keel::StringRef b1 = "burst_a = 41;";
            aux_sess.consoleBuffer().RequestFocus();
            aux_sess.consoleBuffer().SetInput(b1, b1.size());
            comp_drv.StepFrame();
            comp_drv.PressKey(guikit::Key::Enter);
            comp_drv.StepFrame();

            // Wait until the mismatch triggers Resync #1 on the companion side, BEFORE IdeApp answers it
            // (drive eco_app once to send the unsynced delta first, then poll only the companion).
            eco_drv.StepFrame();
            const keel::u64 resync_wait_end = keel::monotonic_ms() + 1000ULL;
            while (!echo_tracker.isAwaitingResync() && keel::monotonic_ms() < resync_wait_end) {
                pollTermComp();
                if (!echo_tracker.isAwaitingResync()) {
                    keel::sleep_ms(1ULL);
                }
            }
            const keel::u32 first_seq = echo_tracker.targetResyncSeq();
            CHECK(first_seq != 0u);
            const keel::StringRef b2 = "burst_b = burst_a + 1; disp(burst_b)";
            // Simulate a second command dispatched during the active resync window (e.g. multi-block paste queue)
            // while the interactive prompt is already in Busy state.
            aux_sess.submitTerminalCommand(b2, 0u);
            CHECK(echo_tracker.isAwaitingResync());
            CHECK(echo_tracker.targetResyncSeq() > first_seq);

            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                pollTermComp();
                return !aux_sess.isBusy() &&
                       !echo_tracker.hasPendingEcho() &&
                       !echo_tracker.isAwaitingResync() &&
                       aux_sess.consoleBuffer().ExportPlainText().contains("42");
            }, 5000ULL));

            const keel::String comp_txt = aux_sess.consoleBuffer().ExportPlainText();
            const keel::String ide_txt = eco_app.session().consoleBuffer().ExportPlainText();
            CHECK(comp_txt == ide_txt);
            CHECK(countSubstr(comp_txt.as_ref(), ">> burst_a = 41;") == 1u);
            CHECK(countSubstr(comp_txt.as_ref(), ">> burst_b = burst_a + 1; disp(burst_b)") == 1u);
        }

        // 33f. Farewell frame survives simultaneous write EOF; closing IDE falls back cleanly to autonomous engine
        {
            IdeCompanionClient z_comp;
            bool z_got_reset = false;
            CHECK(z_comp.connect(eco_app.companionServer().endpoint(), IdeCompanionRole::Terminal));
            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                z_comp.poll(IdeCompanionClientCallbacks{
                    .on_terminal_sync = [&](const IdeCompanionTerminalSync& s) {
                        if (s.full_reset) z_got_reset = true;
                    }
                });
                return z_got_reset;
            }, 3000ULL));

            CHECK(z_comp.sendTerminalSetZoom(1.35f));
            z_comp.disconnect();
            keel::sleep_ms(15ULL);
            // Force a write on the server side to the now-closed client pipe before polling RX
            eco_app.companionServer().broadcastTheme(eco_app.themePreset());

            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                pollTermComp();
                return keel::abs(eco_app.terminalPanel().terminalZoom() - 1.35f) < 0.01f;
            }, 3000ULL));
            eco_app.terminalPanel().setTerminalZoom(1.0f);
            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                pollTermComp();
                return keel::abs(eco_app.session().consoleBuffer().Zoom() - 1.0f) < 0.01f;
            }, 3000ULL));

            // Stop companion server (simulating IDE closing while numkit_terminal stays connected to engine)
            eco_app.companionServer().stop();
            const keel::u64 disc_end = keel::monotonic_ms() + 2000ULL;
            while (term_comp.isConnected() && keel::monotonic_ms() < disc_end) {
                pollTermComp();
                if (term_comp.isConnected()) keel::sleep_ms(2ULL);
            }
            CHECK(!term_comp.isConnected());
            if (!term_comp.isConnected() && aux_sess.hasTerminalReplDelegate()) {
                echo_tracker.reset();
                aux_sess.clearExternalExecState();
                aux_sess.setTerminalReplDelegates({}, {}, {});
            }
            CHECK(!aux_sess.hasTerminalReplDelegate());
            CHECK(!aux_sess.isBusy());

            const keel::StringRef auto_cmd = "disp('autonomous_after_ide_close')";
            aux_sess.consoleBuffer().RequestFocus();
            aux_sess.consoleBuffer().SetInput(auto_cmd, auto_cmd.size());
            comp_drv.StepFrame();
            comp_drv.PressKey(guikit::Key::Enter);
            comp_drv.StepFrame();
            CHECK(pumpUntil(eco_drv, eco_app, [&]() {
                aux_sess.poll();
                return !aux_sess.isBusy() &&
                       aux_sess.consoleBuffer().ExportPlainText().contains("autonomous_after_ide_close");
            }, 5000ULL));
            CHECK(countSubstr(
                aux_sess.consoleBuffer().ExportPlainText().as_ref(),
                ">> disp('autonomous_after_ide_close')"
            ) == 1u);
        }

        term_comp.disconnect();
        aux_sess.stop();
        eco_app.session().stop();
    }

    // ── Test 34: Reactive Virtualized Matrix Auto-Fit (Greedy Horizon, Cross-Tile, High-Water Epoch & Toggle) ──
    {
        IdeApp fit_app;
        CHECK(fit_app.startEngine(numkit_exe.as_ref()));
        guikit::TestDriver fit_drv({1440.0f, 840.0f});
        fit_drv.Mount([&fit_app](guikit::Context& ui) {
            fit_app.render(ui, nullptr);
        }, 2u);

        CHECK(pumpUntil(fit_drv, fit_app, [&]() {
            return fit_app.session().isConnected();
        }, 5000ULL));

        keel::discard(fit_app.session().eval(
            "L_fit = zeros(128, 160); "
            "L_fit(1, 2) = 1234567.8901; "
            "L_fit(90, 3) = -9876543.2109; "
            "L_fit(1, 70) = 555555.4444;"
        ));
        CHECK(pumpUntil(fit_drv, fit_app, [&]() {
            if (fit_app.session().isBusy()) return false;
            const auto ws = fit_app.session().workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "L_fit") return true;
            }
            return false;
        }, 5000ULL));

        fit_app.workspaceModal().view().setColumnWidthSettings({28, 28});
        fit_app.workspaceModal().openVariable("L_fit");
        CHECK(pumpUntil(fit_drv, fit_app, [&]() {
            const InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
            return doc && doc->has_data && doc->root.target == "L_fit" &&
                   fit_drv.Exists("1234567.8901") && fit_drv.Exists("Fit");
        }, 5000ULL));

        const keel::f32 wide_w = fit_app.workspaceModal().activeDocument()->matrix_view.columnWidthFor(0u);
        CHECK(wide_w >= 180.0f);

        // 34a. Clicking `Fit` shrinks ALL newly revealed columns (well beyond initial 6-7 cols at WIDTH=28)
        //      and updates unvisited far column baseline instead of leaving WIDTH=28.
        CHECK(fit_drv.Click("Fit"));
        fit_drv.Settle(3u);
        {
            const InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
            CHECK(doc != nullptr && doc->matrix_view.autoFitColumns());
            if (doc != nullptr) {
                const keel::f32 w0 = doc->matrix_view.columnWidthFor(0u);
                const keel::f32 w1 = doc->matrix_view.columnWidthFor(1u);
                CHECK(w0 < 100.0f);
                CHECK(w1 > w0 + 20.0f);
                for (keel::u64 c = 2u; c <= 14u; ++c) {
                    CHECK(doc->matrix_view.columnWidthFor(c) < 100.0f);
                }
                CHECK(doc->matrix_view.columnWidthFor(150u) < 120.0f);
            }
            // Persisted slider WIDTH stays untouched
            CHECK(fit_app.workspaceModal().view().columnWidthSettings().numeric_chars == 28);
        }

        // 34b. Horizontal scroll across 64-column tile boundary auto-fits newly loaded tile (col 69 = 555555.4444)
        {
            InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
            CHECK(doc != nullptr);
            if (doc != nullptr) {
                doc->matrix_view.setScrollCol(65.0);
                CHECK(pumpUntil(fit_drv, fit_app, [&]() {
                    return fit_drv.Exists("555555.4444");
                }, 5000ULL));
                fit_drv.Settle(2u);
                const keel::f32 w68 = doc->matrix_view.columnWidthFor(68u);
                const keel::f32 w69 = doc->matrix_view.columnWidthFor(69u);
                CHECK(w68 < 100.0f);
                CHECK(w69 > w68 + 15.0f);
            }
        }

        // 34c. Vertical scroll monotonic high-water mark (zero breathing) & Precision epoch reset
        {
            InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
            CHECK(doc != nullptr);
            if (doc != nullptr) {
                doc->matrix_view.setScrollCol(0.0);
                fit_drv.Settle(2u);
                const keel::f32 w2_before = doc->matrix_view.columnWidthFor(2u);
                CHECK(w2_before < 100.0f);

                doc->matrix_view.setScrollRow(80.0);
                CHECK(pumpUntil(fit_drv, fit_app, [&]() {
                    return fit_drv.Exists("-9876543.2109");
                }, 5000ULL));
                fit_drv.Settle(2u);
                const keel::f32 w2_expanded = doc->matrix_view.columnWidthFor(2u);
                CHECK(w2_expanded > w2_before + 20.0f);

                // Scrolling back up must NOT shrink col 2 within the same format epoch
                doc->matrix_view.setScrollRow(0.0);
                fit_drv.Settle(3u);
                CHECK(keel::abs(doc->matrix_view.columnWidthFor(2u) - w2_expanded) < 0.1f);

                // Changing precision resets epoch and shrinks wide col 2 tightly to 1 decimal place
                // (col 0 holding `0.0000` is already at or near `kMinInspectorColChars = 6` min_fit_px).
                const keel::f32 w0_prec4 = doc->matrix_view.columnWidthFor(0u);
                doc->matrix_view.setPrecision(1);
                fit_drv.Settle(3u);
                CHECK(doc->matrix_view.columnWidthFor(0u) <= w0_prec4);
                CHECK(doc->matrix_view.columnWidthFor(2u) < w2_expanded - 20.0f);
            }
        }

        // 34d. Clicking `Fit` again toggles Auto-Fit OFF and restores WIDTH=28
        CHECK(fit_drv.Click("Fit"));
        fit_drv.Settle(2u);
        {
            const InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
            CHECK(doc != nullptr && !doc->matrix_view.autoFitColumns());
            if (doc != nullptr) {
                CHECK(keel::abs(doc->matrix_view.columnWidthFor(0u) - wide_w) < 1.0f);
            }
        }

        // 34e. Right-edge backfill clamp & symmetric ±4 px header-border double-click single-column auto-fit
        {
            keel::discard(fit_app.session().eval(
                "S_fit = zeros(8, 10); S_fit(1, 2) = 123456789.0 + 0.1234;"
            ));
            CHECK(pumpUntil(fit_drv, fit_app, [&]() {
                if (fit_app.session().isBusy()) return false;
                const auto ws = fit_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "S_fit") return true;
                }
                return false;
            }, 5000ULL));
            fit_app.workspaceModal().view().setColumnWidthSettings({28, 28});
            fit_app.workspaceModal().openVariable("S_fit");
            CHECK(pumpUntil(fit_drv, fit_app, [&]() {
                const InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "S_fit" &&
                       fit_drv.Exists("123456789.1234") && fit_drv.Exists("Fit");
            }, 5000ULL));

            InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
            CHECK(doc != nullptr);
            if (doc != nullptr) {
                doc->matrix_view.setScrollCol(5.0);
                fit_drv.Settle(2u);
                CHECK(fit_drv.Click("Fit"));
                fit_drv.Settle(3u);
                CHECK(doc->matrix_view.autoFitColumns());
                CHECK(doc->matrix_view.scrollCol() == 0.0);
                CHECK(doc->matrix_view.columnWidthFor(0u) < 100.0f);
                CHECK(doc->matrix_view.columnWidthFor(1u) > doc->matrix_view.columnWidthFor(0u) + 20.0f);

                // Toggle Fit OFF, then double-click +2.5 px RIGHT of col 0's right border
                // (`DrawTextBox` records `text_box = {cell_rect.x + 6.0f, cell_rect.y, cw - 12.0f, 24.0f}` of `S_fit(1, 2)`).
                CHECK(fit_drv.Click("Fit"));
                fit_drv.Settle(2u);
                const keel::f32 col0_wide = doc->matrix_view.columnWidthFor(0u);
                CHECK(col0_wide >= 180.0f);
                const guikit::Rect cell_ref = fit_drv.GetBounds("123456789.1234");
                CHECK(cell_ref.w > 1.0f);
                CHECK(keel::abs(cell_ref.h - 24.0f) < 0.5f);
                const keel::f32 col0_right_x = cell_ref.x - 6.0f;
                const keel::f32 hdr_center_y = cell_ref.y - 13.0f;
                fit_drv.DoubleClick({col0_right_x + 2.5f, hdr_center_y});
                fit_drv.Settle(2u);
                CHECK(doc->matrix_view.columnWidthFor(0u) < 100.0f);
                CHECK(keel::abs(doc->matrix_view.columnWidthFor(1u) - col0_wide) < 1.0f);
            }
        }

        // 34f. Reactive StructArray (List) Auto-Fit updates automatically on workspace field mutation
        {
            keel::discard(fit_app.session().eval("sa_fit = struct('tag', {'a', 'b'});"));
            CHECK(pumpUntil(fit_drv, fit_app, [&]() {
                if (fit_app.session().isBusy()) return false;
                const auto ws = fit_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "sa_fit") return true;
                }
                return false;
            }, 5000ULL));
            fit_app.workspaceModal().view().setColumnWidthSettings({28, 28});
            fit_app.workspaceModal().openVariable("sa_fit");
            CHECK(pumpUntil(fit_drv, fit_app, [&]() {
                const InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
                return doc && doc->has_data && doc->root.target == "sa_fit" &&
                       doc->inspect_data.node_kind == InspectNodeKind::StructArray &&
                       fit_drv.Exists("tag");
            }, 5000ULL));
            if (fit_drv.Exists("List")) {
                keel::discard(fit_drv.Click("List"));
                fit_drv.Settle(2u);
            }
            CHECK(fit_drv.Click("Fit"));
            fit_drv.Settle(2u);

            const InspectorColumnWidthSettings cw28{28, 28};
            keel::f32 w_tag_short = 0.0f;
            {
                const InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
                CHECK(doc != nullptr && doc->struct_view.structArrayAutoFit());
                if (doc != nullptr) {
                    w_tag_short = doc->struct_view.structArrayColumnWidthFor(2u, cw28);
                }
            }

            keel::discard(fit_app.session().eval(
                "sa_fit(2).tag = 'an_extra_long_struct_array_field_value_after_mutation';"
            ));
            CHECK(pumpUntil(fit_drv, fit_app, [&]() {
                const InspectorDocument* doc = fit_app.workspaceModal().activeDocument();
                if (!doc || fit_app.session().isBusy()) return false;
                return doc->struct_view.structArrayColumnWidthFor(2u, cw28) > w_tag_short + 80.0f;
            }, 5000ULL));
        }

        fit_app.session().stop();
    }

    // ── Test 35: Reactive FilesystemWatcher, Clipboard (Cut/Copy/Paste/Copy Path), Rename, Delete Confirm & Companion Sync ──
    {
        IdeApp fs_app;
        CHECK(fs_app.startEngine(numkit_exe.as_ref()));
        guikit::TestDriver fs_drv({1440.0f, 840.0f});
        fs_drv.Mount([&fs_app](guikit::Context& ui) {
            fs_app.render(ui, nullptr);
        }, 2u);

        CHECK(pumpUntil(fs_drv, fs_app, [&]() {
            return fs_app.session().isConnected();
        }, 5000ULL));

        auto tmp_res = keel::fs_create_temp_dir("nk_fs_reactive_");
        CHECK(tmp_res.is_ok());
        if (tmp_res.is_ok()) {
            const keel::String orig_cwd = keel::String::from(fs_app.session().cwd());
            const keel::String tmp_root = keel::path_normalize(tmp_res.value().as_ref());
            const keel::String orig_file = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "orig.m").as_ref());
            const keel::String ext_file = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "ext_created.m").as_ref());
            const keel::String pkg_dir = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "pkg").as_ref());
            const keel::String pkg_inner = keel::path_normalize(keel::path_join(pkg_dir.as_ref(), "inner.m").as_ref());

            CHECK(keel::fs_write_text(orig_file.as_ref(), "a = 1;\n").is_ok());
            CHECK(keel::fs_create_dir(pkg_dir.as_ref()).is_ok());
            CHECK(keel::fs_write_text(pkg_inner.as_ref(), "b = 2;\n").is_ok());

            keel::discard(fs_app.session().setCwd(tmp_root.as_ref()));
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return fs_app.filesystemPanel().displayedPath() == tmp_root.as_ref() &&
                       fs_drv.Exists("orig.m") &&
                       fs_drv.Exists("pkg");
            }, 5000ULL));

            auto clickInFsTree = [&](keel::StringRef label) -> bool {
                const guikit::Rect tb = fs_app.filesystemPanel().treeBounds();
                const keel::usize n = fs_drv.CountText(label);
                for (keel::usize i = 0u; i < n; ++i) {
                    const guikit::Rect r = fs_drv.GetBounds(label, i);
                    if (tb.Contains(r.Center())) {
                        fs_drv.Click(r.Center());
                        return true;
                    }
                }
                return false;
            };

            // Select `orig.m` and keep focus on the Filesystem TreeView
            CHECK(clickInFsTree("orig.m"));
            fs_drv.Settle(2u);
            CHECK(fs_app.filesystemPanel().selectedPath() == orig_file);

            // 35a. External disk create/remove updates FilesystemPanel automatically (no Refresh click!)
            //      while preserving selection on `orig.m`.
            CHECK(keel::fs_write_text(ext_file.as_ref(), "c = 3;\n").is_ok());
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return fs_drv.Exists("ext_created.m");
            }, 5000ULL));
            CHECK(fs_app.filesystemPanel().selectedPath() == orig_file);

            CHECK(keel::fs_remove(ext_file.as_ref()).is_ok());
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return !fs_drv.Exists("ext_created.m");
            }, 5000ULL));
            CHECK(fs_app.filesystemPanel().selectedPath() == orig_file);

            // 35b. Copy (`Ctrl+C`) + Paste (`Ctrl+V`) keeps system text clipboard untouched;
            //      `Ctrl+Shift+C` writes path to system text clipboard; folder Copy+Paste duplicates recursively.
            fs_drv.GetContext().SetClipboardText("keep_my_editor_code = 42;");
            fs_drv.PressChord(guikit::Key::C, {.ctrl = true});
            fs_drv.Settle(2u);
            CHECK(fs_drv.GetContext().GetClipboardText() == "keep_my_editor_code = 42;");
            CHECK(fs_app.filesystemClipboard().HasFiles());
            CHECK(fs_app.filesystemClipboard().op == guikit::FileClipboardOp::Copy);

            fs_drv.PressChord(guikit::Key::V, {.ctrl = true});
            const keel::String orig_copy = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "orig_copy.m").as_ref());
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return keel::fs_exists(orig_copy.as_ref()) && fs_drv.Exists("orig_copy.m");
            }, 5000ULL));
            CHECK(fs_app.filesystemPanel().selectedPath() == orig_copy);

            fs_drv.PressChord(guikit::Key::C, {.ctrl = true, .shift = true});
            fs_drv.Settle(2u);
            CHECK(fs_drv.GetContext().GetClipboardText() == guikit::FormatNativePath(orig_copy.as_ref()));

            // Duplicate folder `pkg` -> `pkg_copy` with `inner.m`
            CHECK(clickInFsTree("pkg"));
            fs_drv.Settle(2u);
            fs_drv.PressChord(guikit::Key::C, {.ctrl = true});
            fs_drv.Settle(1u);
            fs_drv.PressChord(guikit::Key::V, {.ctrl = true});
            const keel::String pkg_copy = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "pkg_copy").as_ref());
            const keel::String pkg_copy_inner = keel::path_normalize(keel::path_join(pkg_copy.as_ref(), "inner.m").as_ref());
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return keel::fs_is_dir(pkg_copy.as_ref()) && keel::fs_exists(pkg_copy_inner.as_ref()) &&
                       fs_drv.Exists("pkg_copy");
            }, 5000ULL));

            // 35c. Cut (`Ctrl+X`) + Escape cancel; Cut+Paste move rebinds open editor tab;
            //      F2 Rename folder migrates Search Path & rebinds open editor tab.
            CHECK(fs_app.editorPanel().openFile(orig_file.as_ref()));
            keel::discard(fs_app.session().addSearchPath(pkg_dir.as_ref(), false));
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return fs_app.session().isDirOnSearchPath(pkg_dir.as_ref());
            }, 5000ULL));

            CHECK(clickInFsTree("orig.m"));
            fs_drv.Settle(2u);
            fs_drv.PressChord(guikit::Key::X, {.ctrl = true});
            fs_drv.Settle(2u);
            CHECK(fs_app.filesystemPanel().tree().hasActiveCut());
            CHECK(fs_drv.Exists("CUT"));

            // Escape cancels active Cut
            fs_drv.PressKey(guikit::Key::Escape);
            fs_drv.Settle(2u);
            CHECK(!fs_app.filesystemPanel().tree().hasActiveCut());

            // Cut `orig.m` and Paste into folder `pkg`
            fs_drv.PressChord(guikit::Key::X, {.ctrl = true});
            fs_drv.Settle(1u);
            CHECK(clickInFsTree("pkg"));
            fs_drv.Settle(1u);
            fs_drv.PressChord(guikit::Key::V, {.ctrl = true});
            const keel::String moved_orig = keel::path_normalize(keel::path_join(pkg_dir.as_ref(), "orig.m").as_ref());
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return !keel::fs_exists(orig_file.as_ref()) && keel::fs_exists(moved_orig.as_ref());
            }, 5000ULL));
            {
                bool rebound_to_pkg = false;
                const auto docs = fs_app.editorPanel().documents();
                for (keel::usize i = 0u; i < docs.size(); ++i) {
                    if (keel::ascii_equals_ignore_case(
                            keel::path_normalize(docs[i]->file_path.as_ref()).as_ref(),
                            moved_orig.as_ref())) {
                        rebound_to_pkg = true;
                        break;
                    }
                }
                CHECK(rebound_to_pkg);
            }

            // Rename folder `pkg` -> `pkg_renamed` via F2
            CHECK(clickInFsTree("pkg"));
            fs_drv.Settle(1u);
            fs_drv.PressKey(guikit::Key::F2);
            fs_drv.Settle(2u);
            CHECK(fs_drv.ContainsText("Rename 'pkg'"));
            fs_drv.TypeText("pkg_renamed");
            fs_drv.PressKey(guikit::Key::Enter);
            const keel::String pkg_renamed = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "pkg_renamed").as_ref());
            const keel::String moved_renamed_orig = keel::path_normalize(keel::path_join(pkg_renamed.as_ref(), "orig.m").as_ref());
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return keel::fs_is_dir(pkg_renamed.as_ref()) &&
                       !keel::fs_exists(pkg_dir.as_ref()) &&
                       fs_app.session().isDirOnSearchPath(pkg_renamed.as_ref()) &&
                       !fs_app.session().isDirOnSearchPath(pkg_dir.as_ref());
            }, 5000ULL));
            {
                bool rebound_to_renamed = false;
                const auto docs = fs_app.editorPanel().documents();
                for (keel::usize i = 0u; i < docs.size(); ++i) {
                    if (keel::ascii_equals_ignore_case(
                            keel::path_normalize(docs[i]->file_path.as_ref()).as_ref(),
                            moved_renamed_orig.as_ref())) {
                        rebound_to_renamed = true;
                        break;
                    }
                }
                CHECK(rebound_to_renamed);
            }

            // 35d. Delete confirmation modal (`Delete` + `Esc` cancel, then `Delete` + `Enter` confirm)
            CHECK(clickInFsTree("orig_copy.m"));
            fs_drv.Settle(1u);
            fs_drv.PressKey(guikit::Key::Delete);
            fs_drv.Settle(2u);
            CHECK(fs_drv.Exists("Delete File"));
            CHECK(keel::fs_exists(orig_copy.as_ref()));
            fs_drv.PressKey(guikit::Key::Escape);
            fs_drv.Settle(2u);
            CHECK(!fs_app.filesystemPanel().isSubModalOpen());
            CHECK(keel::fs_exists(orig_copy.as_ref()));

            fs_drv.PressKey(guikit::Key::Delete);
            fs_drv.Settle(2u);
            CHECK(fs_drv.Exists("Delete File"));
            fs_drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return !keel::fs_exists(orig_copy.as_ref()) && !fs_drv.Exists("orig_copy.m");
            }, 5000ULL));

            // Companion IPC bidirectional FileClipboardData sync
            IdeCompanionClient fs_comp;
            CHECK(fs_comp.connect(fs_app.companionServer().endpoint(), IdeCompanionRole::Filesystem));
            guikit::FileClipboardData comp_clip{};
            bool got_clip_sync = false;
            auto pollComp = [&]() {
                fs_comp.poll(IdeCompanionClientCallbacks{
                    .on_fs_clipboard_sync = [&](const guikit::FileClipboardData& c) {
                        comp_clip = c.Clone();
                        got_clip_sync = true;
                    }
                });
            };
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                pollComp();
                return fs_app.companionServer().hasConnectedRole(IdeCompanionRole::Filesystem);
            }, 3000ULL));

            CHECK(clickInFsTree("pkg_renamed"));
            fs_drv.Settle(1u);
            fs_drv.PressChord(guikit::Key::C, {.ctrl = true});
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                pollComp();
                return got_clip_sync &&
                       comp_clip.op == guikit::FileClipboardOp::Copy &&
                       keel::ascii_equals_ignore_case(comp_clip.FirstPath(), pkg_renamed.as_ref());
            }, 3000ULL));

            guikit::FileClipboardData from_comp{};
            from_comp.SetSingle(guikit::FileClipboardOp::Cut, moved_renamed_orig.as_ref());
            CHECK(fs_comp.sendFsClipboardChanged(from_comp));
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return fs_app.filesystemClipboard().op == guikit::FileClipboardOp::Cut &&
                       keel::ascii_equals_ignore_case(
                           fs_app.filesystemClipboard().FirstPath(),
                           moved_renamed_orig.as_ref()
                       );
            }, 3000ULL));

            // 35e. Companion clipboard preservation on broadcastEngineEndpoint,
            //      auto-suggested default New File names + live validation,
            //      filter-aware selection preservation, and clean/dirty tab deletion handling.
            {
                bool got_sync = false;
                guikit::FileClipboardData sync_clip{};
                fs_app.companionServer().broadcastEngineEndpoint(
                    "ep_test",
                    guikit::ThemePreset::Dark,
                    tmp_root.as_ref(),
                    {},
                    {},
                    guikit::SyntaxPreset::Auto,
                    false,
                    fs_app.filesystemClipboard()
                );
                CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                    fs_comp.poll(IdeCompanionClientCallbacks{
                        .on_sync_state = [&](const IdeCompanionSyncSnapshot& snap) {
                            sync_clip = snap.fs_clipboard.Clone();
                            got_sync = true;
                        }
                    });
                    return got_sync;
                }, 3000ULL));
                CHECK(sync_clip.op == guikit::FileClipboardOp::Cut);
                CHECK(keel::ascii_equals_ignore_case(sync_clip.FirstPath(), moved_renamed_orig.as_ref()));
            }
            fs_comp.disconnect();

            // Auto-suggested default names: script1.m then script2.m
            const keel::String script1_path = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "script1.m").as_ref());
            const keel::String script2_path = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "script2.m").as_ref());
            const keel::String script1_ren_path = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "script1_ren.m").as_ref());
            const keel::String script0_early_path = keel::path_normalize(keel::path_join(tmp_root.as_ref(), "script0_early.m").as_ref());

            fs_drv.Click(fs_drv.GetBounds(fs_app.filesystemPanel().newFileButtonId()).Center());
            fs_drv.Settle(2u);
            CHECK(fs_drv.Exists("Create New File"));
            fs_drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return keel::fs_exists(script1_path.as_ref()) && fs_drv.Exists("script1.m");
            }, 5000ULL));

            fs_drv.Click(fs_drv.GetBounds(fs_app.filesystemPanel().newFileButtonId()).Center());
            fs_drv.Settle(2u);
            CHECK(fs_drv.Exists("Create New File"));
            fs_drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return keel::fs_exists(script2_path.as_ref()) && fs_drv.Exists("script2.m");
            }, 5000ULL));

            // Invalid name rejected inline inside New File modal
            fs_drv.Click(fs_drv.GetBounds(fs_app.filesystemPanel().newFileButtonId()).Center());
            fs_drv.Settle(2u);
            CHECK(fs_drv.Exists("Create New File"));
            fs_drv.PressKey(guikit::Key::Backspace);
            fs_drv.TypeText("bad|name.m");
            fs_drv.PressKey(guikit::Key::Enter);
            fs_drv.Settle(2u);
            CHECK(fs_app.filesystemPanel().isSubModalOpen());
            CHECK(fs_drv.ContainsText("Name cannot contain"));
            fs_drv.PressKey(guikit::Key::Escape);
            fs_drv.Settle(2u);
            CHECK(!fs_app.filesystemPanel().isSubModalOpen());

            // Filter-aware selection preservation across external creation above selected row
            const guikit::Vec2 filter_pt = fs_drv.GetBounds("Filter files...").Center();
            fs_drv.Click(filter_pt);
            fs_drv.Settle(1u);
            fs_drv.TypeText("script");
            fs_drv.Settle(2u);
            CHECK(clickInFsTree("script2.m"));
            fs_drv.Settle(2u);
            CHECK(keel::ascii_equals_ignore_case(fs_app.filesystemPanel().selectedPath().data() ? fs_app.filesystemPanel().selectedPath() : keel::StringRef{}, script2_path.as_ref()));

            CHECK(keel::fs_write_text(script0_early_path.as_ref(), "% early\n").is_ok());
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return fs_drv.Exists("script0_early.m");
            }, 5000ULL));
            CHECK(keel::ascii_equals_ignore_case(fs_app.filesystemPanel().selectedPath(), script2_path.as_ref()));

            // Clear filter before rename/delete tab checks
            fs_drv.Click(filter_pt);
            fs_drv.Settle(1u);
            fs_drv.PressChord(guikit::Key::A, {.ctrl = true});
            fs_drv.PressKey(guikit::Key::Backspace);
            fs_drv.Settle(2u);

            // Rename script1.m -> script1_ren.m rebinds its open tab
            auto findDocByPath = [&](keel::StringRef p) -> ScriptDocument* {
                const auto docs = fs_app.editorPanel().documents();
                for (keel::usize i = 0u; i < docs.size(); ++i) {
                    if (keel::ascii_equals_ignore_case(
                            keel::path_normalize(docs[i]->file_path.as_ref()).as_ref(), p)) {
                        return docs[i].get();
                    }
                }
                return nullptr;
            };
            CHECK(findDocByPath(script1_path.as_ref()) != nullptr);
            CHECK(findDocByPath(script2_path.as_ref()) != nullptr);

            CHECK(clickInFsTree("script1.m"));
            fs_drv.Settle(1u);
            fs_drv.PressKey(guikit::Key::F2);
            fs_drv.Settle(2u);
            fs_drv.PressChord(guikit::Key::A, {.ctrl = true});
            fs_drv.TypeText("script1_ren.m");
            fs_drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return keel::fs_exists(script1_ren_path.as_ref()) &&
                       findDocByPath(script1_ren_path.as_ref()) != nullptr;
            }, 5000ULL));
            CHECK(findDocByPath(script1_path.as_ref()) == nullptr);

            // Deleting clean script1_ren.m closes its tab
            CHECK(clickInFsTree("script1_ren.m"));
            fs_drv.Settle(1u);
            fs_drv.PressKey(guikit::Key::Delete);
            fs_drv.Settle(2u);
            fs_drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return !keel::fs_exists(script1_ren_path.as_ref()) &&
                       findDocByPath(script1_ren_path.as_ref()) == nullptr;
            }, 5000ULL));

            // Deleting dirty script2.m removes it from disk while keeping its tab open and dirty
            ScriptDocument* s2_doc = findDocByPath(script2_path.as_ref());
            CHECK(s2_doc != nullptr);
            if (s2_doc != nullptr) {
                s2_doc->text_doc.SetText("% unsaved edits\n");
                CHECK(s2_doc->isDirty());
            }
            CHECK(clickInFsTree("script2.m"));
            fs_drv.Settle(1u);
            fs_drv.PressKey(guikit::Key::Delete);
            fs_drv.Settle(2u);
            fs_drv.PressKey(guikit::Key::Enter);
            CHECK(pumpUntil(fs_drv, fs_app, [&]() {
                return !keel::fs_exists(script2_path.as_ref());
            }, 5000ULL));
            ScriptDocument* s2_after = findDocByPath(script2_path.as_ref());
            CHECK(s2_after != nullptr);
            CHECK(s2_after != nullptr && s2_after->isDirty());

            if (!orig_cwd.empty()) {
                keel::discard(fs_app.session().setCwd(orig_cwd.as_ref()));
                keel::discard(pumpUntil(fs_drv, fs_app, [&]() {
                    return fs_app.filesystemPanel().displayedPath() == orig_cwd.as_ref();
                }, 5000ULL));
            }
            fs_drv.Settle(2u);
            keel::discard(keel::fs_remove_all(tmp_root.as_ref()));
        }

        fs_app.session().stop();
    }

    // ── Test 36: File -> Open Folder... (`Ctrl+Shift+O`) with native dialog, Back history & virtual fallback ──
    {
        IdeApp of_app;
        CHECK(of_app.startEngine(numkit_exe.as_ref()));
        guikit::TestDriver of_drv({1440.0f, 840.0f});
        of_drv.Mount([&of_app](guikit::Context& ui) {
            of_app.render(ui, nullptr);
        }, 2u);

        CHECK(pumpUntil(of_drv, of_app, [&]() {
            return of_app.session().isConnected();
        }, 5000ULL));

        auto dir_a_res = keel::fs_create_temp_dir("nk_open_folder_a_");
        auto dir_b_res = keel::fs_create_temp_dir("nk_open_folder_b_");
        CHECK(dir_a_res.is_ok());
        CHECK(dir_b_res.is_ok());
        if (dir_a_res.is_ok() && dir_b_res.is_ok()) {
            const keel::String orig_cwd = keel::String::from(of_app.session().cwd());
            const keel::String dir_a = keel::path_normalize(dir_a_res.value().as_ref());
            const keel::String dir_b = keel::path_normalize(dir_b_res.value().as_ref());
            const keel::String file_a = keel::path_normalize(keel::path_join(dir_a.as_ref(), "in_a.m").as_ref());
            const keel::String file_b = keel::path_normalize(keel::path_join(dir_b.as_ref(), "in_b.m").as_ref());

            CHECK(keel::fs_write_text(file_a.as_ref(), "va = 1;\n").is_ok());
            CHECK(keel::fs_write_text(file_b.as_ref(), "vb = 2;\n").is_ok());

            bool native_dialogs = true;
            keel::String mock_pick = dir_a.clone();
            guikit::FileDialogKind last_kind = guikit::FileDialogKind::OpenFile;
            keel::String last_title{};
            keel::u32 dialog_calls = 0u;

            guikit::WindowHostService mock_host{};
            mock_host.supportsFileDialogs = [&native_dialogs]() { return native_dialogs; };
            mock_host.showFileDialog = [&](const guikit::FileDialogOptions& opts) {
                ++dialog_calls;
                last_kind = opts.kind;
                last_title = keel::String::from(opts.title);
                guikit::FileDialogResult res{};
                res.supported = true;
                res.accepted = !mock_pick.empty();
                if (res.accepted) {
                    res.paths.push_back(mock_pick.clone());
                }
                return res;
            };
            of_drv.GetContext().SetWindowHostService(keel::move(mock_host));
            of_drv.Settle(2u);

            // 36a. File -> Open Folder... via menu click sets live engine CWD + WorkingDirBar + FilesystemPanel
            CHECK(of_drv.Click("File"));
            CHECK(of_drv.Exists("Open Folder..."));
            CHECK(of_drv.Click("Open Folder..."));
            CHECK(dialog_calls == 1u);
            CHECK(last_kind == guikit::FileDialogKind::SelectFolder);
            CHECK(last_title == "Open Folder");
            CHECK(pumpUntil(of_drv, of_app, [&]() {
                return keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_a.as_ref()) &&
                       keel::ascii_equals_ignore_case(of_app.toolbar().workingDirBar().currentPath(), dir_a.as_ref()) &&
                       keel::ascii_equals_ignore_case(of_app.filesystemPanel().displayedPath(), dir_a.as_ref()) &&
                       of_drv.Exists("in_a.m");
            }, 5000ULL));

            CHECK(of_app.session().eval("chk36 = exist('in_a.m', 'file');", false) != 0u);
            CHECK(pumpUntil(of_drv, of_app, [&]() {
                if (of_app.session().isBusy()) return false;
                const auto ws = of_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "chk36" && ws[i].preview == "2") {
                        return true;
                    }
                }
                return false;
            }, 5000ULL));

            // 36b. Ctrl+Shift+O global menu accelerator switches to dir_b and Back navigates back to dir_a
            mock_pick = dir_b.clone();
            of_drv.PressChord(guikit::Key::O, {.ctrl = true, .shift = true});
            CHECK(pumpUntil(of_drv, of_app, [&]() {
                return dialog_calls == 2u &&
                       keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_b.as_ref()) &&
                       keel::ascii_equals_ignore_case(of_app.toolbar().workingDirBar().currentPath(), dir_b.as_ref()) &&
                       keel::ascii_equals_ignore_case(of_app.filesystemPanel().displayedPath(), dir_b.as_ref()) &&
                       of_drv.Exists("in_b.m");
            }, 5000ULL));

            of_drv.Click(of_drv.GetBounds(of_app.toolbar().workingDirBar().backButtonId()).Center());
            CHECK(pumpUntil(of_drv, of_app, [&]() {
                return keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_a.as_ref()) &&
                       keel::ascii_equals_ignore_case(of_app.filesystemPanel().displayedPath(), dir_a.as_ref()) &&
                       of_drv.Exists("in_a.m");
            }, 5000ULL));

            // 36b-ii. Stale filter clears automatically when switching folders via Open Folder...
            of_drv.Click(of_drv.GetBounds("Filter files...").Center());
            of_drv.Settle(1u);
            of_drv.TypeText("in_a");
            of_drv.Settle(2u);
            CHECK(of_drv.Exists("in_a.m"));
            mock_pick = dir_b.clone();
            of_drv.PressChord(guikit::Key::O, {.ctrl = true, .shift = true});
            CHECK(pumpUntil(of_drv, of_app, [&]() {
                return keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_b.as_ref()) &&
                       keel::ascii_equals_ignore_case(of_app.filesystemPanel().displayedPath(), dir_b.as_ref()) &&
                       of_drv.Exists("in_b.m");
            }, 5000ULL));
            of_drv.Click(of_drv.GetBounds("in_b.m").Center());
            of_drv.Settle(2u);
            CHECK(of_drv.Exists("Filter files..."));

            // 36b-iii. File -> Open Recent Folder submenu switches back to dir_a, and Clear Recent Folders keeps active dir
            const keel::String dir_a_disp = WorkingDirBar::formatDisplayPath(dir_a.as_ref());
            CHECK(of_drv.Click("File"));
            CHECK(of_drv.MoveTo("Open Recent Folder"));
            of_drv.GetContext().AdvanceTime(0.30);
            of_drv.Settle(2u);
            CHECK(of_drv.Exists(dir_a_disp.as_ref()));
            CHECK(of_drv.Click(dir_a_disp.as_ref()));
            CHECK(pumpUntil(of_drv, of_app, [&]() {
                return keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_a.as_ref()) &&
                       keel::ascii_equals_ignore_case(of_app.filesystemPanel().displayedPath(), dir_a.as_ref()) &&
                       of_drv.Exists("in_a.m");
            }, 5000ULL));

            CHECK(of_drv.Click("File"));
            CHECK(of_drv.MoveTo("Open Recent Folder"));
            of_drv.GetContext().AdvanceTime(0.30);
            of_drv.Settle(2u);
            CHECK(of_drv.Click("Clear Recent Folders"));
            of_drv.Settle(2u);
            CHECK(of_app.toolbar().workingDirBar().recentDirectories().size() == 1u);

            // 36b-iv. Unified File -> Open... routes through WindowHostService even when MainWindow* is null
            mock_pick = file_b.clone();
            CHECK(of_drv.Click("File"));
            CHECK(of_drv.Exists("Open..."));
            CHECK(of_drv.Click("Open..."));
            CHECK(last_kind == guikit::FileDialogKind::OpenFile);
            {
                bool file_b_open = false;
                const auto docs = of_app.editorPanel().documents();
                for (keel::usize i = 0u; i < docs.size(); ++i) {
                    if (keel::ascii_equals_ignore_case(
                            keel::path_normalize(docs[i]->file_path.as_ref()).as_ref(),
                            file_b.as_ref())) {
                        file_b_open = true;
                        break;
                    }
                }
                CHECK(file_b_open);
            }

            // 36b-v. Ctrl+Shift+O works inside FilesystemModal (shared FilesystemView)
            mock_pick = dir_b.clone();
            of_app.filesystemModal().open();
            of_drv.Settle(2u);
            of_drv.PressChord(guikit::Key::O, {.ctrl = true, .shift = true});
            CHECK(pumpUntil(of_drv, of_app, [&]() {
                return keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_b.as_ref()) &&
                       keel::ascii_equals_ignore_case(of_app.filesystemModal().tree().displayedPath(), dir_b.as_ref());
            }, 5000ULL));
            of_app.filesystemModal().close();
            of_drv.Settle(2u);

            // 36b-vi. Ctrl+Shift+O works inside TerminalModal (shared TerminalView)
            mock_pick = dir_a.clone();
            of_app.terminalModal().open();
            of_drv.Settle(2u);
            of_drv.PressChord(guikit::Key::O, {.ctrl = true, .shift = true});
            CHECK(pumpUntil(of_drv, of_app, [&]() {
                return keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_a.as_ref());
            }, 5000ULL));
            of_app.terminalModal().close();
            of_drv.Settle(2u);

            // 36b-vii. Deleted folder in Open Recent Folder shows Danger toast and prunes dead MRU entry
            auto dir_gone_res = keel::fs_create_temp_dir("nk_open_folder_gone_");
            CHECK(dir_gone_res.is_ok());
            if (dir_gone_res.is_ok()) {
                const keel::String dir_gone = keel::path_normalize(dir_gone_res.value().as_ref());
                mock_pick = dir_gone.clone();
                of_drv.PressChord(guikit::Key::O, {.ctrl = true, .shift = true});
                CHECK(pumpUntil(of_drv, of_app, [&]() {
                    return keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_gone.as_ref());
                }, 5000ULL));

                mock_pick = dir_a.clone();
                of_drv.PressChord(guikit::Key::O, {.ctrl = true, .shift = true});
                CHECK(pumpUntil(of_drv, of_app, [&]() {
                    return keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_a.as_ref());
                }, 5000ULL));

                CHECK(keel::fs_remove_all(dir_gone.as_ref()).is_ok());
                guikit::ClearToasts(of_drv.GetContext());
                const keel::String dir_gone_disp = WorkingDirBar::formatDisplayPath(dir_gone.as_ref());
                CHECK(of_drv.Click("File"));
                CHECK(of_drv.MoveTo("Open Recent Folder"));
                of_drv.GetContext().AdvanceTime(0.30);
                of_drv.Settle(2u);
                CHECK(of_drv.Click(dir_gone_disp.as_ref()));
                of_drv.Settle(2u);
                CHECK(of_drv.Exists("Cannot Open Folder"));
                CHECK(keel::ascii_equals_ignore_case(keel::path_normalize(of_app.session().cwd()).as_ref(), dir_a.as_ref()));
                bool still_in_mru = false;
                const auto rec_after = of_app.toolbar().workingDirBar().recentDirectories();
                for (keel::usize i = 0u; i < rec_after.size(); ++i) {
                    if (keel::ascii_equals_ignore_case(rec_after[i].as_ref(), dir_gone.as_ref())) {
                        still_in_mru = true;
                        break;
                    }
                }
                CHECK(!still_in_mru);
            }

            // 36b-viii. File -> Open... failure displays "Cannot Open File" Danger toast
            guikit::ClearToasts(of_drv.GetContext());
            mock_pick = keel::path_normalize(keel::path_join(dir_a.as_ref(), "ghost_missing.m").as_ref());
            CHECK(of_drv.Click("File"));
            CHECK(of_drv.Click("Open..."));
            of_drv.Settle(2u);
            CHECK(of_drv.Exists("Cannot Open File"));

            // 36c. Virtual FS / headless fallback opens in-app FolderPickerModal
            native_dialogs = false;
            of_drv.Settle(2u);
            CHECK(of_drv.Click("File"));
            CHECK(of_drv.Click("Open Folder..."));
            CHECK(of_app.folderPicker().IsOpen());
            CHECK(of_drv.Click("Cancel"));
            of_drv.Settle(2u);
            CHECK(!of_app.folderPicker().IsOpen());

            if (!orig_cwd.empty()) {
                keel::discard(of_app.session().setCwd(orig_cwd.as_ref()));
                keel::discard(pumpUntil(of_drv, of_app, [&]() {
                    return of_app.filesystemPanel().displayedPath() == orig_cwd.as_ref();
                }, 5000ULL));
            }
            of_drv.Settle(2u);
            keel::discard(keel::fs_remove_all(dir_a.as_ref()));
            keel::discard(keel::fs_remove_all(dir_b.as_ref()));
        }

        of_app.session().stop();
    }

    // ------------------------------------------------------------------------
    // Scenario 37: Multi-split code editors — active script & Run follow cursor focus and tab clicks
    // ------------------------------------------------------------------------
    {
        keel::println("[TEST] Scenario 37: Multi-split active editor follows cursor focus and tab clicks...");
        IdeApp ms_app;
        CHECK(ms_app.startEngine(numkit_exe.as_ref()));
        auto ms_tmp = keel::fs_create_temp_dir("nk_ms_");
        CHECK(ms_tmp.is_ok());
        if (ms_tmp.is_ok()) {
            const keel::String ms_dir = keel::path_normalize(ms_tmp->as_ref());
            const keel::String left_path = keel::path_normalize(keel::path_join(ms_dir.as_ref(), "split_left.m").as_ref());
            const keel::String right_path = keel::path_normalize(keel::path_join(ms_dir.as_ref(), "split_right.m").as_ref());
            CHECK(keel::fs_write_text(left_path.as_ref(), "ans_split = 111;\n").is_ok());
            CHECK(keel::fs_write_text(right_path.as_ref(), "ans_split = 222;\n").is_ok());

            ms_app.editorPanel().closeDocument(0u); // remove initial Untitled1.m so both splits are clean single tabs
            CHECK(ms_app.editorPanel().openFile(left_path.as_ref()));
            const keel::String left_dock = ms_app.editorPanel().activeDocument()->dock_id.clone();
            CHECK(ms_app.editorPanel().openFile(right_path.as_ref()));
            const keel::String right_dock = ms_app.editorPanel().activeDocument()->dock_id.clone();

            guikit::TestDriver ms_drv({1280.0f, 760.0f});
            ms_drv.Mount([&](guikit::Context& ui) {
                ms_app.render(ui, nullptr, "Headless Test");
            }, 3u);

            // Split right_dock side-by-side to the right of left_dock inside "scripts"
            const keel::u32 left_node = ms_app.dockLayout().FindPanelNode(left_dock.as_ref());
            CHECK(left_node != guikit::kDockInvalidNode);
            CHECK(ms_app.dockLayout().MovePanelToNode(right_dock.as_ref(), left_node, guikit::DockSide::Right, 0.5f));
            ms_app.dockLayout().SetPanelGroup(right_dock.as_ref(), "scripts");
            CHECK(ms_app.dockLayout().SetActivePanel(right_dock.as_ref()));
            ms_drv.StepFrame();
            ms_drv.GetContext().AdvanceTime(0.35);
            ms_drv.Settle(3u);
            CHECK(ms_app.editorPanel().activeDocument() != nullptr);
            CHECK(ms_app.editorPanel().activeDocument()->title == "split_right.m");

            // Locate both split tab headers (headless mode skips TitleBar, so tabs sit around y=34)
            guikit::Rect left_tab_rect{};
            const keel::usize n_lt = ms_drv.CountText("split_left.m");
            for (keel::usize ti = 0u; ti < n_lt; ++ti) {
                const guikit::Rect cand = ms_drv.GetBounds("split_left.m", ti);
                if (cand.y >= 20.0f && cand.y < 220.0f) {
                    left_tab_rect = cand;
                    break;
                }
            }
            guikit::Rect right_tab_rect{};
            const keel::usize n_rt = ms_drv.CountText("split_right.m");
            for (keel::usize ti = 0u; ti < n_rt; ++ti) {
                const guikit::Rect cand = ms_drv.GetBounds("split_right.m", ti);
                if (cand.y >= 20.0f && cand.y < 220.0f) {
                    right_tab_rect = cand;
                    break;
                }
            }
            CHECK(left_tab_rect.w > 10.0f);
            CHECK(right_tab_rect.w > 10.0f);
            CHECK(right_tab_rect.x > left_tab_rect.Right() + 60.0f);

            // Click directly inside split_left.m's code editor body (NOT its tab header)
            ms_drv.Click({left_tab_rect.Center().x, left_tab_rect.Bottom() + 50.0f});
            ms_drv.Settle(3u);
            CHECK(ms_app.editorPanel().activeDocument() != nullptr);
            CHECK(ms_app.editorPanel().activeDocument()->title == "split_left.m");
            CHECK(ms_app.dockLayout().ActivePanelInGroup("scripts") == left_dock.as_ref());
            CHECK(ms_drv.GetContext().IsFocusWithin(ms_app.editorPanel().activeDocument()->editor_id));

            // Run active script -> executes split_left.m (ans_split == 111)
            ms_app.editorPanel().runActiveScript(ms_app.session(), false);
            CHECK(pumpUntil(ms_drv, ms_app, [&]() {
                const auto ws = ms_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "ans_split" && ws[i].preview == "111") {
                        return true;
                    }
                }
                return false;
            }, 5000ULL));

            // Click inside Terminal -> editor loses focus, yet split_left.m stays the active script
            const guikit::Rect term_tab_rect = ms_drv.GetBounds("Terminal");
            ms_drv.Click({term_tab_rect.Center().x, term_tab_rect.Bottom() + 40.0f});
            ms_drv.Settle(2u);
            CHECK(ms_app.editorPanel().activeDocument() != nullptr);
            CHECK(ms_app.editorPanel().activeDocument()->title == "split_left.m");
            CHECK(ms_app.dockLayout().ActivePanelInGroup("scripts") == left_dock.as_ref());

            // Click the TAB HEADER of split_right.m -> activates split_right.m AND moves caret focus into it
            ms_drv.GetContext().AdvanceTime(0.5);
            ms_drv.Click(right_tab_rect.Center());
            ms_drv.Settle(3u);
            CHECK(ms_app.editorPanel().activeDocument() != nullptr);
            CHECK(ms_app.editorPanel().activeDocument()->title == "split_right.m");
            CHECK(ms_app.dockLayout().ActivePanelInGroup("scripts") == right_dock.as_ref());
            CHECK(ms_drv.GetContext().IsFocusWithin(ms_app.editorPanel().activeDocument()->editor_id));

            // Run active script -> executes split_right.m (ans_split == 222)
            ms_app.editorPanel().runActiveScript(ms_app.session(), false);
            CHECK(pumpUntil(ms_drv, ms_app, [&]() {
                const auto ws = ms_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "ans_split" && ws[i].preview == "222") {
                        return true;
                    }
                }
                return false;
            }, 5000ULL));

            // Opening an already-open script in the other split transfers caret focus too
            ms_drv.Click({left_tab_rect.Center().x, left_tab_rect.Bottom() + 50.0f});
            ms_drv.Settle(3u);
            CHECK(ms_app.editorPanel().activeDocument()->title == "split_left.m");
            CHECK(ms_app.editorPanel().openFile(right_path.as_ref()));
            ms_drv.Settle(3u);
            CHECK(ms_app.editorPanel().activeDocument()->title == "split_right.m");
            CHECK(ms_drv.GetContext().IsFocusWithin(ms_app.editorPanel().activeDocument()->editor_id));

            // Open a 3rd script (docks into active RIGHT split) and close it via Ctrl+W:
            // active script & caret focus MUST stay on split_right.m in the RIGHT split (not jump left!)
            const keel::String right2_path = keel::path_normalize(keel::path_join(ms_dir.as_ref(), "split_right_2.m").as_ref());
            CHECK(keel::fs_write_text(right2_path.as_ref(), "ans_split = 333;\n").is_ok());
            CHECK(ms_app.editorPanel().openFile(right2_path.as_ref()));
            const keel::String right2_dock = ms_app.editorPanel().activeDocument()->dock_id.clone();
            ms_drv.Settle(3u);
            const keel::u32 right_node = ms_app.dockLayout().FindPanelNode(right_dock.as_ref());
            CHECK(ms_app.dockLayout().FindPanelNode(right2_dock.as_ref()) == right_node);
            CHECK(ms_app.editorPanel().activeDocument()->title == "split_right_2.m");
            CHECK(ms_drv.GetContext().IsFocusWithin(ms_app.editorPanel().activeDocument()->editor_id));

            ms_drv.PressKey(guikit::Key::W, {.ctrl = true});
            ms_drv.Settle(3u);
            CHECK(ms_app.editorPanel().activeDocument() != nullptr);
            CHECK(ms_app.editorPanel().activeDocument()->title == "split_right.m");
            CHECK(ms_app.dockLayout().ActivePanelInGroup("scripts") == right_dock.as_ref());
            CHECK(ms_drv.GetContext().IsFocusWithin(ms_app.editorPanel().activeDocument()->editor_id));

            // Global fallback F5 while Terminal holds focus runs the active script (split_right.m -> 222)
            keel::discard(ms_app.session().eval("ans_split = 0;\n"));
            CHECK(pumpUntil(ms_drv, ms_app, [&]() {
                const auto ws = ms_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "ans_split" && ws[i].preview == "0") {
                        return true;
                    }
                }
                return false;
            }, 5000ULL));
            ms_drv.Click({term_tab_rect.Center().x, term_tab_rect.Bottom() + 40.0f});
            ms_drv.Settle(2u);
            ms_drv.PressKey(guikit::Key::F5);
            CHECK(pumpUntil(ms_drv, ms_app, [&]() {
                const auto ws = ms_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "ans_split" && ws[i].preview == "222") {
                        return true;
                    }
                }
                return false;
            }, 5000ULL));

            // Global fallback Ctrl+N while Terminal holds focus creates a new tab in the active RIGHT split & focuses it
            ms_drv.PressKey(guikit::Key::N, {.ctrl = true});
            ms_drv.Settle(3u);
            CHECK(ms_app.editorPanel().activeDocument() != nullptr);
            CHECK(ms_app.editorPanel().activeDocument()->title.as_ref().starts_with("Untitled"));
            CHECK(ms_app.dockLayout().FindPanelNode(ms_app.editorPanel().activeDocument()->dock_id.as_ref()) == right_node);
            CHECK(ms_drv.GetContext().IsFocusWithin(ms_app.editorPanel().activeDocument()->editor_id));

            keel::discard(keel::fs_remove_all(ms_dir.as_ref()));
        }
        ms_app.session().stop();
    }

    // ------------------------------------------------------------------------
    // Scenario 38: Figure style patches, baseline restore, auto vs explicit color, and PaperWhite export
    // ------------------------------------------------------------------------
    {
        keel::println("[TEST] Scenario 38: Figure style patches and baseline restoration...");
        IdeApp fp_app;
        CHECK(fp_app.startEngine(numkit_exe.as_ref()));
        guikit::TestDriver fp_drv({1024.0f, 700.0f});
        fp_drv.Mount([&](guikit::Context& ui) {
            fp_app.render(ui, nullptr, "Headless Test");
        }, 2u);

        EngineFigureHost host;
        host.bindSession(&fp_app.session());

        keel::discard(fp_app.session().eval(
            "close all; figure; "
            "subplot(1,2,1); plot(1:5, 1:5); hold on; plot(1:5, 2:6, 'r+'); title('Main'); xlabel('X'); "
            "subplot(1,2,2); surf(peaks(12)); colormap(parula);",
            true
        ));
        CHECK(pumpUntil(fp_drv, fp_app, [&]() {
            return !fp_app.session().isBusy() && fp_app.session().figures().size() == 1u;
        }, 8000ULL));

        const keel::i32 fid = fp_app.session().figures()[0u].node_id;
        auto fetchScene = [&](FigureViewResponse& out_wire, guikit::plot::FigureSceneView& out_view, keel::Arena& arena) -> bool {
            FigureViewRequest vreq;
            vreq.fig_node_id = fid;
            bool done = false;
            bool ok_res = false;
            keel::discard(fp_app.session().queryFigureView(vreq, [&](keel::u32, bool ok, FigureViewResponse r, keel::StringRef) {
                done = true;
                ok_res = ok && r.ok;
                out_wire = keel::move(r);
            }));
            if (!pumpUntil(fp_drv, fp_app, [&]() { return done; }, 8000ULL) || !ok_res) return false;
            out_view = EngineFigureHost::projectWireFigure(out_wire, arena);
            return true;
        };

        auto waitInteracts = [&](keel::u32 expected_wait_ms = 5000ULL) {
            fp_drv.Settle(2u);
            keel::discard(pumpUntil(fp_drv, fp_app, [&]() {
                return !fp_app.session().isBusy();
            }, expected_wait_ms));
            fp_drv.Settle(2u);
        };

        keel::Arena a0(256u * 1024u);
        FigureViewResponse w0;
        guikit::plot::FigureSceneView s0;
        CHECK(fetchScene(w0, s0, a0));
        CHECK(s0.axes.size() == 2u);
        if (s0.axes.size() == 2u) {
            const keel::i32 ax1_id = s0.axes[0u].nodeId;
            const keel::i32 ax2_id = s0.axes[1u].nodeId;
            CHECK(!s0.axes[0u].has3DContent);
            CHECK(s0.axes[1u].has3DContent);
            CHECK(s0.axes[0u].series.size() >= 2u);
            const guikit::Color orig_auto = s0.axes[0u].series[0u].color;

            // Switch subplot 2 to Top (XY) -> has3DContent must remain true
            guikit::plot::FigureStylePatch vp;
            vp.op = guikit::plot::FigurePatchOp::SetView3D;
            vp.f64A = 0.0;
            vp.f64B = 90.0;
            host.ApplyStylePatch(fid, ax2_id, vp);
            waitInteracts();

            // Multi-subplot grid minor + dashed
            guikit::plot::FigureStylePatch gp;
            gp.op = guikit::plot::FigurePatchOp::SetGridMinor;
            gp.axisMask = guikit::plot::kAxisMaskX | guikit::plot::kAxisMaskY;
            gp.boolParam = true;
            host.ApplyStylePatch(fid, guikit::plot::kAllAxesScope, gp);
            gp.op = guikit::plot::FigurePatchOp::SetGridStyle;
            gp.u8Param = keel::to_underlying(guikit::plot::LineStyle::Dashed);
            host.ApplyStylePatch(fid, guikit::plot::kAllAxesScope, gp);
            waitInteracts();

            // Non-destructive label hiding on subplot 1
            guikit::plot::FigureStylePatch lp;
            lp.op = guikit::plot::FigurePatchOp::SetLabelVisible;
            lp.u8Param = keel::to_underlying(guikit::plot::PlotLabelSlot::Title);
            lp.boolParam = false;
            host.ApplyStylePatch(fid, ax1_id, lp);
            waitInteracts();

            // Theme DarkCanvas + Okabe-Ito series palette
            guikit::plot::FigureStylePatch tp;
            tp.op = guikit::plot::FigurePatchOp::SetCanvasTheme;
            tp.u8Param = keel::to_underlying(guikit::plot::FigureCanvasTheme::DarkCanvas);
            host.ApplyStylePatch(fid, guikit::plot::kAllAxesScope, tp);
            tp.op = guikit::plot::FigurePatchOp::SetSeriesPalette;
            tp.u8Param = keel::to_underlying(guikit::plot::SeriesPalette::OkabeIto);
            host.ApplyStylePatch(fid, guikit::plot::kAllAxesScope, tp);
            waitInteracts();

            // Colormap coolwarm + Invert on subplot 2
            guikit::plot::FigureStylePatch cp;
            cp.op = guikit::plot::FigurePatchOp::SetColormap;
            cp.strParam = keel::String::from("coolwarm");
            host.ApplyStylePatch(fid, ax2_id, cp);
            cp.op = guikit::plot::FigurePatchOp::SetColormapReversed;
            cp.boolParam = true;
            host.ApplyStylePatch(fid, ax2_id, cp);
            waitInteracts();

            // Verify patched state
            keel::Arena a1(256u * 1024u);
            FigureViewResponse w1;
            guikit::plot::FigureSceneView s1;
            CHECK(fetchScene(w1, s1, a1));
            CHECK(s1.axes.size() == 2u);
            if (s1.axes.size() == 2u) {
                CHECK(s1.canvasTheme == guikit::plot::FigureCanvasTheme::DarkCanvas);
                CHECK(s1.seriesPalette == guikit::plot::SeriesPalette::OkabeIto);
                CHECK(s1.bgColor.r < 60u && s1.bgColor.g < 60u && s1.bgColor.b < 60u);
                CHECK(s1.axes[0u].xMinorGrid && s1.axes[0u].yMinorGrid &&
                      s1.axes[0u].gridLineStyle == guikit::plot::LineStyle::Dashed);
                CHECK(s1.axes[1u].xMinorGrid && s1.axes[1u].yMinorGrid &&
                      s1.axes[1u].gridLineStyle == guikit::plot::LineStyle::Dashed);
                CHECK(!s1.axes[0u].titleVisible && s1.axes[0u].title == "Main");
                CHECK(s1.axes[1u].has3DContent);
                CHECK(s1.axes[1u].colormapName == "coolwarm" && s1.axes[1u].colormapReversed);
                CHECK(!s1.axes[1u].colormapLut.empty() &&
                      s1.axes[1u].colormapLut[0u].r > s1.axes[1u].colormapLut[255u].r);
                CHECK(s1.axes[0u].series.size() >= 2u);
                if (s1.axes[0u].series.size() >= 2u) {
                    const guikit::Color c0 = s1.axes[0u].series[0u].color;
                    const guikit::Color c1 = s1.axes[0u].series[1u].color;
                    CHECK(c0.r == 0u && c0.g == 114u && c0.b == 178u);
                    CHECK(c1.r == 230u && c1.g == 159u && c1.b == 0u);
                }
            }

            // AsShown DarkCanvas SVG export preserves #141820 dark background + dashed grid
            {
                FigureExportRequest ereq;
                ereq.fig_node_id = fid;
                ereq.format = FigureExportFormat::Svg;
                ereq.width_px = 480u;
                ereq.height_px = 320u;
                ereq.return_bytes = true;
                ereq.force_paper_white = false;
                bool exp_done = false;
                FigureExportResponse eresp;
                keel::discard(fp_app.session().figureExport(ereq, [&](keel::u32, FigureExportResponse r) {
                    exp_done = true;
                    eresp = keel::move(r);
                }));
                CHECK(pumpUntil(fp_drv, fp_app, [&]() { return exp_done; }, 8000ULL));
                CHECK(eresp.ok && !eresp.bytes.empty());
                const keel::StringRef svg_txt(reinterpret_cast<const char*>(eresp.bytes.data()), eresp.bytes.size());
                CHECK(svg_txt.contains("#141820"));
                CHECK(svg_txt.contains("stroke-dasharray=\"10 6\""));
                CHECK(!svg_txt.contains("fill=\"#181818\""));
            }

            // PaperWhite SVG export overrides dark canvas to white while live scene stays dark
            {
                FigureExportRequest ereq;
                ereq.fig_node_id = fid;
                ereq.format = FigureExportFormat::Svg;
                ereq.width_px = 480u;
                ereq.height_px = 320u;
                ereq.return_bytes = true;
                ereq.force_paper_white = true;
                bool exp_done = false;
                FigureExportResponse eresp;
                keel::discard(fp_app.session().figureExport(ereq, [&](keel::u32, FigureExportResponse r) {
                    exp_done = true;
                    eresp = keel::move(r);
                }));
                CHECK(pumpUntil(fp_drv, fp_app, [&]() { return exp_done; }, 8000ULL));
                CHECK(eresp.ok && !eresp.bytes.empty());
                const keel::StringRef svg_txt(reinterpret_cast<const char*>(eresp.bytes.data()), eresp.bytes.size());
                CHECK(svg_txt.contains("#ffffff") || svg_txt.contains("rgb(255,255,255)") || svg_txt.contains("#FFFFFF"));
            }

            // ResetCategory(All) restores baseline
            guikit::plot::FigureStylePatch rp;
            rp.op = guikit::plot::FigurePatchOp::ResetCategory;
            rp.u8Param = keel::to_underlying(guikit::plot::StyleResetCategory::All);
            host.ApplyStylePatch(fid, guikit::plot::kAllAxesScope, rp);
            waitInteracts();

            keel::Arena a2(256u * 1024u);
            FigureViewResponse w2;
            guikit::plot::FigureSceneView s2;
            CHECK(fetchScene(w2, s2, a2));
            CHECK(s2.axes.size() == 2u);
            if (s2.axes.size() == 2u) {
                CHECK(s2.canvasTheme == guikit::plot::FigureCanvasTheme::Default);
                CHECK(s2.bgColor.r > 200u && s2.bgColor.g > 200u && s2.bgColor.b > 200u);
                CHECK(s2.axes[0u].titleVisible && s2.axes[0u].title == "Main");
                CHECK(!s2.axes[0u].xMinorGrid && s2.axes[0u].gridLineStyle == guikit::plot::LineStyle::Solid);
                CHECK(keel::abs(s2.axes[1u].viewAz - (-37.5)) < 1e-3 &&
                      keel::abs(s2.axes[1u].viewEl - 30.0) < 1e-3);
                CHECK(s2.axes[0u].series.size() >= 2u);
                if (s2.axes[0u].series.size() >= 2u) {
                    const guikit::Color c0 = s2.axes[0u].series[0u].color;
                    const guikit::Color c1 = s2.axes[0u].series[1u].color;
                    CHECK(c0.r == orig_auto.r && c0.g == orig_auto.g && c0.b == orig_auto.b);
                    CHECK(c1.r == 255u && c1.g == 0u && c1.b == 0u);
                }
            }

            // Re-running a script into the same figure(1) preserves figure-level Line Palette via DefaultAxesColorOrder
            // while keeping explicit colors ('g-o', 'b-s', 'm-^') exact; clf('reset') clears theme & palette.
            {
                guikit::plot::FigureStylePatch pal_p;
                pal_p.op = guikit::plot::FigurePatchOp::SetSeriesPalette;
                pal_p.u8Param = keel::to_underlying(guikit::plot::SeriesPalette::Monochrome);
                host.ApplyStylePatch(fid, guikit::plot::kAllAxesScope, pal_p);
                waitInteracts();

                keel::discard(fp_app.session().eval(
                    "figure(1); clf; plot(1:5, [2 4 1 5 3], 'g-o');", true));
                CHECK(pumpUntil(fp_drv, fp_app, [&]() { return !fp_app.session().isBusy(); }, 8000ULL));

                keel::Arena a3(256u * 1024u);
                FigureViewResponse w3;
                guikit::plot::FigureSceneView s3;
                CHECK(fetchScene(w3, s3, a3));
                CHECK(s3.hasCustomSeriesPalette);
                CHECK(s3.seriesPalette == guikit::plot::SeriesPalette::Monochrome);
                CHECK(s3.axes.size() == 1u);
                if (s3.axes.size() == 1u && !s3.axes[0u].series.empty()) {
                    const guikit::Color cg = s3.axes[0u].series[0u].color;
                    CHECK(cg.r == 0u && cg.g == 255u && cg.b == 0u);
                    // Zoom in, hold on new blue line, then Reset restores new plot limits [1..5]/[1..6] & preserves colors
                    guikit::plot::AxesLimitsCommit lc;
                    lc.hasXLim = true; lc.xLo = 2.0; lc.xHi = 3.0;
                    lc.hasYLim = true; lc.yLo = 2.0; lc.yHi = 4.0;
                    host.CommitAxesLimits(fid, s3.axes[0u].nodeId, lc);
                    waitInteracts();

                    keel::discard(fp_app.session().eval("hold on; plot(1:5, [6 5 4 3 2], 'b-s');", true));
                    CHECK(pumpUntil(fp_drv, fp_app, [&]() { return !fp_app.session().isBusy(); }, 8000ULL));

                    guikit::plot::FigureStylePatch rp2;
                    rp2.op = guikit::plot::FigurePatchOp::ResetCategory;
                    rp2.u8Param = keel::to_underlying(guikit::plot::StyleResetCategory::All);
                    host.ApplyStylePatch(fid, guikit::plot::kAllAxesScope, rp2);
                    waitInteracts();

                    keel::Arena a4(256u * 1024u);
                    FigureViewResponse w4;
                    guikit::plot::FigureSceneView s4;
                    CHECK(fetchScene(w4, s4, a4));
                    CHECK(!s4.hasCustomSeriesPalette);
                    CHECK(s4.axes.size() == 1u && s4.axes[0u].series.size() >= 2u);
                    if (s4.axes.size() == 1u && s4.axes[0u].series.size() >= 2u) {
                        CHECK(s4.axes[0u].xLo <= 1.0 + 1e-6 && s4.axes[0u].xHi >= 5.0 - 1e-6);
                        CHECK(s4.axes[0u].yHi >= 6.0 - 1e-6);
                        CHECK(s4.axes[0u].series[0u].color.g == 255u && s4.axes[0u].series[0u].color.r == 0u);
                        CHECK(s4.axes[0u].series[1u].color.b == 255u && s4.axes[0u].series[1u].color.r == 0u);
                    }
                }

                // Re-plotting WITHOUT clf (after hold off) preserves custom figure palette for auto-colored lines
                // while explicit 'm-^' stays magenta; clf('reset') clears theme & palette.
                {
                    guikit::plot::FigureStylePatch pal_p2;
                    pal_p2.op = guikit::plot::FigurePatchOp::SetSeriesPalette;
                    pal_p2.u8Param = keel::to_underlying(guikit::plot::SeriesPalette::HighContrast);
                    host.ApplyStylePatch(fid, guikit::plot::kAllAxesScope, pal_p2);
                    waitInteracts();

                    keel::discard(fp_app.session().eval(
                        "hold off; figure(1); plot(1:4, [3 1 4 2], 'm-^');", true));
                    CHECK(pumpUntil(fp_drv, fp_app, [&]() { return !fp_app.session().isBusy(); }, 8000ULL));

                    keel::Arena a_noclf(256u * 1024u);
                    FigureViewResponse w_noclf;
                    guikit::plot::FigureSceneView s_noclf;
                    CHECK(fetchScene(w_noclf, s_noclf, a_noclf));
                    CHECK(s_noclf.hasCustomSeriesPalette);
                    CHECK(s_noclf.axes.size() == 1u && !s_noclf.axes[0u].series.empty());
                    if (s_noclf.axes.size() == 1u && !s_noclf.axes[0u].series.empty()) {
                        const guikit::Color cm = s_noclf.axes[0u].series[0u].color;
                        CHECK(cm.r == 255u && cm.g == 0u && cm.b == 255u);
                    }

                    // Auto-colored line after clf inherits HighContrast color[0] = (0, 68, 136)
                    keel::discard(fp_app.session().eval("clf; plot(1:4, [1 2 3 4]);", true));
                    CHECK(pumpUntil(fp_drv, fp_app, [&]() { return !fp_app.session().isBusy(); }, 8000ULL));
                    keel::Arena a_auto(256u * 1024u);
                    FigureViewResponse w_auto;
                    guikit::plot::FigureSceneView s_auto;
                    CHECK(fetchScene(w_auto, s_auto, a_auto));
                    CHECK(s_auto.hasCustomSeriesPalette);
                    if (s_auto.axes.size() == 1u && !s_auto.axes[0u].series.empty()) {
                        const guikit::Color ca = s_auto.axes[0u].series[0u].color;
                        CHECK(ca.r == 0u && ca.g == 68u && ca.b == 136u);
                    }

                    // clf('reset') wipes both custom palette and theme metadata
                    keel::discard(fp_app.session().eval("clf('reset'); plot(1:4, [1 2 3 4]);", true));
                    CHECK(pumpUntil(fp_drv, fp_app, [&]() { return !fp_app.session().isBusy(); }, 8000ULL));
                    keel::Arena a_rst(256u * 1024u);
                    FigureViewResponse w_rst;
                    guikit::plot::FigureSceneView s_rst;
                    CHECK(fetchScene(w_rst, s_rst, a_rst));
                    CHECK(!s_rst.hasCustomSeriesPalette);
                    CHECK(s_rst.canvasTheme == guikit::plot::FigureCanvasTheme::Default);
                }

                // FitCLim vs SetCLimAuto on uint8 image [40..180]
                keel::discard(fp_app.session().eval(
                    "figure(1); clf; imagesc(uint8([40 90; 120 180]));", true));
                CHECK(pumpUntil(fp_drv, fp_app, [&]() { return !fp_app.session().isBusy(); }, 8000ULL));

                keel::Arena a5(256u * 1024u);
                FigureViewResponse w5;
                guikit::plot::FigureSceneView s5;
                CHECK(fetchScene(w5, s5, a5));
                CHECK(s5.axes.size() == 1u);
                if (s5.axes.size() == 1u) {
                    const keel::i32 img_ax = s5.axes[0u].nodeId;
                    guikit::plot::FigureStylePatch fit_p;
                    fit_p.op = guikit::plot::FigurePatchOp::FitCLim;
                    host.ApplyStylePatch(fid, img_ax, fit_p);
                    waitInteracts();

                    keel::Arena a6(256u * 1024u);
                    FigureViewResponse w6;
                    guikit::plot::FigureSceneView s6;
                    CHECK(fetchScene(w6, s6, a6));
                    CHECK(s6.axes.size() == 1u);
                    if (s6.axes.size() == 1u) {
                        CHECK(!s6.axes[0u].climAuto);
                        CHECK(keel::abs(s6.axes[0u].cLo - 40.0) < 1e-6);
                        CHECK(keel::abs(s6.axes[0u].cHi - 180.0) < 1e-6);
                    }

                    guikit::plot::FigureStylePatch auto_p;
                    auto_p.op = guikit::plot::FigurePatchOp::SetCLimAuto;
                    host.ApplyStylePatch(fid, img_ax, auto_p);
                    waitInteracts();

                    keel::Arena a7(256u * 1024u);
                    FigureViewResponse w7;
                    guikit::plot::FigureSceneView s7;
                    CHECK(fetchScene(w7, s7, a7));
                    CHECK(s7.axes.size() == 1u && s7.axes[0u].climAuto);
                }
            }
        }

        keel::discard(fp_app.session().eval("close all;", true));
        keel::discard(pumpUntil(fp_drv, fp_app, [&]() { return !fp_app.session().isBusy(); }, 5000ULL));
        fp_app.session().stop();
    }

    // ------------------------------------------------------------------------
    // Scenario 39: File-scoped closed-tab breakpoints, line snapping, busy/paused Stop
    // ------------------------------------------------------------------------
    {
        keel::println("[TEST] Scenario 39: File-scoped closed-tab breakpoints and cancelable debug continue...");
        const auto tmp_base = keel::fs_temp_dir();
        CHECK(tmp_base.is_ok());
        const keel::String d39 = keel::path_join(
            tmp_base.value().as_ref(),
            keel::format("nk_ide_dbg39_{}", keel::monotonic_ns()).as_ref()
        );
        CHECK(keel::fs_create_dirs(d39.as_ref()).is_ok());

        const keel::String place39 = keel::path_join(d39.as_ref(), "place_elements.m");
        const keel::StringRef place39_src =
            "function y = place_elements(x)\n"
            "% 2\n% 3\n% 4\n% 5\n% 6\n% 7\n% 8\n% 9\n% 10\n% 11\n% 12\n"
            "y = x + 1;\n"
            "end\n";
        CHECK(keel::fs_write_text(place39.as_ref(), place39_src).is_ok());

        const keel::String helper39 = keel::path_join(d39.as_ref(), "helper_fn.m");
        const keel::StringRef helper39_src =
            "function y = helper_fn(x)\n"   // 1 (header bp -> snaps to 3)
            "% comment\n"                    // 2
            "y = x * 2;\n"                   // 3 (first exec line)
            "end\n";                         // 4
        CHECK(keel::fs_write_text(helper39.as_ref(), helper39_src).is_ok());

        const keel::String main39 = keel::path_join(d39.as_ref(), "main_sscan.m");
        const keel::StringRef main39_src =
            "% 1\n% 2\n% 3\n% 4\n% 5\n% 6\n% 7\n% 8\n% 9\n% 10\n% 11\n% 12\n"
            "v1 = place_elements(4);\n"      // 13
            "v2 = helper_fn(v1);\n"          // 14
            "while true\n"                   // 15
            "  v2 = v2 + 1;\n"               // 16
            "end\n";                         // 17
        CHECK(keel::fs_write_text(main39.as_ref(), main39_src).is_ok());

        IdeApp d_app;
        CHECK(d_app.startEngine(numkit_exe.as_ref()));
        guikit::TestDriver d_drv({1024.0f, 700.0f});
        d_drv.Mount([&](guikit::Context& ui) {
            d_app.render(ui, nullptr, "Headless Test");
        }, 2u);

        CHECK(d_app.editorPanel().openFile(helper39.as_ref()));
        if (ScriptDocument* hdoc = d_app.editorPanel().activeDocument()) {
            hdoc->breakpoints.push_back(1u);
            IdeSavedBreakpointFile bf;
            bf.path = helper39.clone();
            bf.lines.push_back(1u);
            d_app.editorPanel().importSavedBreakpoints(keel::ArrayRef<IdeSavedBreakpointFile>(&bf, 1u));
        }
        const keel::i32 helper_idx = d_app.editorPanel().activeIndex();
        d_app.editorPanel().closeDocument(keel::as<keel::usize>(helper_idx));

        // Closed-tab breakpoint survives JSON round-trip.
        const auto exported = d_app.editorPanel().exportSavedBreakpoints();
        CHECK(exported.size() >= 1u);
        IdeSessionState s_state;
        s_state.breakpoints.reserve(exported.size());
        for (keel::usize i = 0u; i < exported.size(); ++i) {
            s_state.breakpoints.push_back(exported[i].clone());
        }
        const keel::String json = serializeIdeSessionJson(s_state);
        IdeSessionState parsed_state;
        CHECK(parseIdeSessionJson(json.as_ref(), parsed_state));
        CHECK(parsed_state.breakpoints.size() == exported.size());

        CHECK(d_app.editorPanel().openFile(main39.as_ref()));
        if (ScriptDocument* mdoc = d_app.editorPanel().activeDocument()) {
            mdoc->breakpoints.push_back(13u);
        }
        d_app.editorPanel().runActiveScript(d_app.session(), false);
        CHECK(pumpUntil(d_drv, d_app, [&]() {
            return d_app.session().isDebugPaused() &&
                   !d_app.session().isBusy() &&
                   d_app.session().debugState().line == 13u;
        }, 8000ULL));

        // Continue skips place_elements.m:13 and snaps helper_fn.m:1 -> line 3, auto-opening tab with gutter bp.
        d_app.editorPanel().dispatchDebugAction(d_app.session(), WireDebugAction::Continue);
        CHECK(pumpUntil(d_drv, d_app, [&]() {
            const ScriptDocument* active = d_app.editorPanel().activeDocument();
            return d_app.session().isDebugPaused() &&
                   !d_app.session().isBusy() &&
                   d_app.session().debugState().line == 3u &&
                   active != nullptr && active->title == "helper_fn.m" &&
                   !active->breakpoints.empty();
        }, 8000ULL));

        // Continue into infinite loop -> immediately busy & NOT paused -> Stop cancels cleanly with no Error: line.
        d_app.editorPanel().dispatchDebugAction(d_app.session(), WireDebugAction::Continue);
        CHECK(d_app.session().isBusy());
        CHECK(!d_app.session().isDebugPaused());
        d_drv.Settle(2u);
        d_app.editorPanel().dispatchDebugAction(d_app.session(), WireDebugAction::Stop);
        CHECK(pumpUntil(d_drv, d_app, [&]() {
            return !d_app.session().isBusy() && !d_app.session().isDebugPaused();
        }, 8000ULL));
        CHECK(d_app.session().debugState().cancelled);
        const keel::String tx = d_app.session().transcript();
        CHECK(tx.find("Error:") == keel::kInvalidIndex);

        d_app.session().stop();
        keel::discard(keel::fs_remove_all(d39.as_ref()));
    }

    // Scenario 40: Run Section (line > 10) with trailing local function & nested script breakpoint (0 bps in caller).
    {
        auto tmp40 = keel::fs_temp_dir();
        CHECK(tmp40.is_ok());
        const keel::String d40 = keel::path_join(tmp40.value().as_ref(), "nk_ide_test40");
        keel::discard(keel::fs_remove_all(d40.as_ref()));
        CHECK(keel::fs_create_dirs(d40.as_ref()).is_ok());

        const keel::String nested40 = keel::path_join(d40.as_ref(), "nested_step.m");
        CHECK(keel::fs_write_text(nested40.as_ref(), "n_out = n_in * 3;\n").is_ok());

        const keel::String sec40 = keel::path_join(d40.as_ref(), "multi_sec.m");
        const keel::StringRef sec40_src =
            "%% Section 1\n"                 // 1
            "a0 = 1;\n"                      // 2
            "% 3\n% 4\n% 5\n% 6\n% 7\n% 8\n% 9\n% 10\n"
            "%% Section 2\n"                 // 11
            "n_in = sec_helper(4);\n"        // 12
            "nested_step;\n"                 // 13
            "final40 = n_out + 1;\n"         // 14
            "function y = sec_helper(x)\n"   // 15
            "y = x + 6;\n"                   // 16
            "end\n";                         // 17
        CHECK(keel::fs_write_text(sec40.as_ref(), sec40_src).is_ok());

        IdeApp s_app;
        CHECK(s_app.startEngine(numkit_exe.as_ref()));
        guikit::TestDriver s_drv({1024.0f, 700.0f});
        s_drv.Mount([&](guikit::Context& ui) {
            s_app.render(ui, nullptr, "Headless Test");
        }, 2u);

        CHECK(s_app.editorPanel().openFile(nested40.as_ref()));
        if (ScriptDocument* ndoc = s_app.editorPanel().activeDocument()) {
            ndoc->breakpoints.push_back(1u);
            IdeSavedBreakpointFile bf;
            bf.path = nested40.clone();
            bf.lines.push_back(1u);
            s_app.editorPanel().importSavedBreakpoints(keel::ArrayRef<IdeSavedBreakpointFile>(&bf, 1u));
        }

        CHECK(s_app.editorPanel().openFile(sec40.as_ref()));
        if (ScriptDocument* mdoc = s_app.editorPanel().activeDocument()) {
            mdoc->cursor_line = 12u;
        }
        s_app.editorPanel().runActiveSection(s_app.session());
        CHECK(pumpUntil(s_drv, s_app, [&]() {
            const ScriptDocument* active = s_app.editorPanel().activeDocument();
            return s_app.session().isDebugPaused() &&
                   !s_app.session().isBusy() &&
                   s_app.session().debugState().line == 1u &&
                   active != nullptr && active->title == "nested_step.m";
        }, 8000ULL));

        s_app.editorPanel().dispatchDebugAction(s_app.session(), WireDebugAction::Continue);
        CHECK(pumpUntil(s_drv, s_app, [&]() {
            return !s_app.session().isBusy() && !s_app.session().isDebugPaused();
        }, 8000ULL));
        CHECK(s_app.session().lastEvalResponse().ok);

        s_app.session().stop();
        keel::discard(keel::fs_remove_all(d40.as_ref()));
    }

    // ── Scenario 41: FiguresModal clean modal header chrome & Popover Escape priority ──
    {
        keel::println("[TEST] Scenario 41: FiguresModal header chrome isolation and Popover Escape dismissal...");
        IdeApp m_app;
        CHECK(m_app.startEngine(numkit_exe.as_ref()));
        guikit::TestDriver m_drv({1280.0f, 800.0f});
        m_drv.Mount([&](guikit::Context& ui) {
            m_app.render(ui, nullptr, "Headless Test");
        }, 2u);

        keel::discard(m_app.session().eval("figure(1); plot([1 2 3], [4 5 6]);", true));
        CHECK(pumpUntil(m_drv, m_app, [&]() {
            return !m_app.session().isBusy() && !m_app.session().figures().empty();
        }, 8000ULL));

        const keel::i32 fid = m_app.session().figures()[0u].node_id;
        m_app.figuresModal().openFigure(fid);
        CHECK(pumpUntil(m_drv, m_app, [&]() {
            return m_app.figuresModal().isOpen() &&
                   m_app.figuresModal().view().hasFigure() &&
                   m_drv.Exists("Axes");
        }, 8000ULL));
        m_drv.Settle(3u);

        // Modal HeaderBar must not register OS CloseButton/MaximizeButton/Caption at modal header y
        const guikit::Rect axes_btn_r = m_drv.GetBounds("Axes");
        CHECK(axes_btn_r.w > 10.0f);
        const keel::f32 modal_hdr_y = axes_btn_r.y - 54.0f;
        const keel::f32 modal_right_x = 1280.0f * 0.91f - 18.0f;
        CHECK(m_drv.Ui().ResolveWindowHitRegion({modal_right_x, modal_hdr_y}) == guikit::WindowHitRegion::Client);
        CHECK(m_drv.Ui().ResolveWindowHitRegion({640.0f, modal_hdr_y}) == guikit::WindowHitRegion::Client);

        // Opening `Axes` Popover inside FiguresModal and pressing Escape closes ONLY the Popover, NOT FiguresModal!
        m_drv.Click(axes_btn_r.Center());
        m_drv.Settle(3u);
        CHECK(m_drv.Ui().HasOpenTransientOverlay());
        CHECK(m_app.figuresModal().isOpen());

        m_drv.PressKey(guikit::Key::Escape);
        m_drv.Settle(3u);
        CHECK(!m_drv.Ui().HasOpenTransientOverlay());
        CHECK(m_app.figuresModal().isOpen());

        // Second Escape (with no transient popover open) dismisses FiguresModal cleanly
        m_drv.PressKey(guikit::Key::Escape);
        m_drv.Settle(3u);
        CHECK(!m_app.figuresModal().isOpen());

        m_app.session().stop();
    }

    // ── Scenario 42: FiguresGallery right-aligned Reset All & Close All buttons ──
    {
        keel::println("[TEST] Scenario 42: FiguresGallery Reset All button and cross-view baseline restore...");
        auto g_app_ptr = keel::make_unique<IdeApp>();
        IdeApp& g_app = *g_app_ptr;
        CHECK(g_app.startEngine(numkit_exe.as_ref()));
        auto g_drv_ptr = keel::make_unique<guikit::TestDriver>(guikit::Vec2{1800.0f, 900.0f});
        guikit::TestDriver& g_drv = *g_drv_ptr;
        g_drv.Mount([&](guikit::Context& ui) {
            g_app.render(ui, nullptr, "Headless Test");
        }, 2u);

        keel::discard(g_app.session().eval("close all; figure(1); plot(0:10, 0:10); figure(2); plot(0:10, (0:10).^2);", true));
        CHECK(pumpUntil(g_drv, g_app, [&]() {
            return !g_app.session().isBusy() && g_app.session().figures().size() == 2u;
        }, 8000ULL));
        g_drv.Settle(3u);

        const keel::i32 fid1 = g_app.session().figures()[0u].node_id;
        g_app.figuresModal().openFigure(fid1);
        CHECK(pumpUntil(g_drv, g_app, [&]() {
            return g_app.figuresModal().isOpen() &&
                   g_app.figuresModal().view().hasFigure() &&
                   !g_app.figuresModal().view().layoutBoxes().empty();
        }, 8000ULL));

        // Zoom in on Figure 1 and switch to Dark Canvas theme, then close modal
        {
            const guikit::Rect pr = g_app.figuresModal().view().layoutBoxes()[0u].plotRect;
            const guikit::Vec2 center = pr.Center();
            g_drv.GetContext().OnMouseMove(center);
            g_drv.StepFrame();
            g_drv.GetContext().OnMouseWheel(0.0f, 2.0f);
            g_drv.StepFrame();
            g_drv.GetContext().AdvanceTime(0.20);
            CHECK(pumpUntil(g_drv, g_app, [&]() {
                return !g_app.figuresModal().view().interactiveStates().empty() &&
                       (g_app.figuresModal().view().interactiveStates()[0u].xHi -
                        g_app.figuresModal().view().interactiveStates()[0u].xLo) < 9.0;
            }, 8000ULL));

            CHECK(g_drv.Click("Theme"));
            g_drv.Settle(2u);
            CHECK(g_drv.Click("Dark Canvas"));
            CHECK(pumpUntil(g_drv, g_app, [&]() {
                return !g_app.session().isBusy() &&
                       g_app.figuresModal().view().figureData().canvas_theme == 2u;
            }, 8000ULL));
        }

        g_app.figuresModal().close();
        g_drv.Settle(3u);

        // Verify right-aligned toolbar layout: `[1x] [16:9] ... [Reset All] [Close All]`
        CHECK(!g_drv.Exists("Reset"));
        CHECK(g_drv.Exists("Reset All"));
        CHECK(g_drv.Exists("Close All"));
        {
            const guikit::Rect asp_r = g_drv.GetBounds("16:9");
            const guikit::Rect rst_r = g_drv.GetBounds("Reset All");
            const guikit::Rect cls_r = g_drv.GetBounds("Close All");
            CHECK(asp_r.w > 1.0f && rst_r.w > 1.0f && cls_r.w > 1.0f);
            CHECK(rst_r.x > asp_r.Right());
            CHECK(cls_r.x > rst_r.Right());
            CHECK(keel::abs(rst_r.Center().y - cls_r.Center().y) < 4.0f);
        }

        // Reset all figures via direct right-aligned Reset All button and confirm Figure 1 returns to [0, 10] & default theme
        CHECK(g_drv.Click("Reset All"));
        CHECK(pumpUntil(g_drv, g_app, [&]() {
            return !g_app.session().isBusy();
        }, 8000ULL));
        g_drv.Settle(3u);

        g_app.figuresModal().openFigure(fid1);
        CHECK(pumpUntil(g_drv, g_app, [&]() {
            return g_app.figuresModal().isOpen() &&
                   g_app.figuresModal().view().hasFigure() &&
                   !g_app.figuresModal().view().interactiveStates().empty() &&
                   keel::abs(g_app.figuresModal().view().interactiveStates()[0u].xLo - 0.0) < 1e-3 &&
                   keel::abs(g_app.figuresModal().view().interactiveStates()[0u].xHi - 10.0) < 1e-3 &&
                   g_app.figuresModal().view().figureData().canvas_theme == 0u;
        }, 8000ULL));
        g_app.figuresModal().close();
        g_app.session().stop();
    }

    // ── Scenario 43: Zero-RTT pushed FigureViewResp adoption & FigureFrameAckReq credit ack ──
    {
        keel::println("[TEST] Scenario 43: Zero-RTT pushed FigureViewResp adoption and ack...");
        auto pair_res = keel::ipc::IpcChannel::create_pair({.magic = kIdeMagic});
        CHECK(pair_res.is_ok());
        if (pair_res.is_ok()) {
            keel::ipc::IpcChannel server = keel::move(pair_res.value().second);
            keel::ipc::IpcChannel client = keel::move(pair_res.value().first);

            auto sess_ptr = keel::make_unique<EngineSession>();
            EngineSession& sess = *sess_ptr;
            sess.attachChannel(keel::move(client));

            FigureListResponse fl;
            fl.scene_generation = 7u;
            fl.current_figure_id = 42;
            WireFigureSummary ws;
            ws.node_id = 42;
            ws.number = 1;
            ws.generation = 3u;
            ws.visible = true;
            ws.axes_count = 1u;
            ws.display_title = keel::String::from("Figure 1: Live");
            fl.figures.push_back(keel::move(ws));
            auto flf = encode_figure_list_resp(0u, fl);
            CHECK(flf.is_ok() && server.send(flf.value()).is_ok());

            auto vr_ptr = keel::make_unique<FigureViewResponse>();
            vr_ptr->ok = true;
            vr_ptr->fig_node_id = 42;
            vr_ptr->fig_number = 1;
            vr_ptr->scene_generation = 7u;
            vr_ptr->display_title = keel::String::from("Figure 1: Live");
            auto vrf = encode_figure_view_resp(0u, *vr_ptr);
            CHECK(vrf.is_ok() && server.send(vrf.value()).is_ok());

            sess.poll();
            CHECK(sess.pushedFigureViewRevision() == 1u);
            const auto* pushed = sess.findPushedFigureView(42);
            CHECK(pushed != nullptr && pushed->view && pushed->view->scene_generation == 7u);

            // Confirm EngineSession::poll() sent FigureFrameAckReq with pushed seq 1.
            bool saw_ack = false;
            for (keel::usize i = 0u; i < 8u; ++i) {
                auto rx = server.try_recv();
                if (!rx.is_ok() || !rx.value().has_value()) break;
                const auto& fr = rx.value().value();
                if (static_cast<IdeMsgType>(fr.msg_type) == IdeMsgType::FigureFrameAckReq) {
                    auto ack = decode_figure_frame_ack_req(fr.bytes());
                    CHECK(ack.is_ok() && ack.value() == 1u);
                    saw_ack = true;
                }
            }
            CHECK(saw_ack);

            // Confirm EngineFigureHost adopts pushed frame zero-copy without sending QueryFigureViewReq.
            auto host_ptr = keel::make_unique<EngineFigureHost>();
            EngineFigureHost& host = *host_ptr;
            host.bindSession(&sess);
            keel::Arena arena(64u * 1024u);
            guikit::plot::FigureSceneView scene{};
            CHECK(host.TryGetFigureScene(42, 3u, arena, scene));
            CHECK(scene.figNodeId == 42 && scene.sceneGeneration == 7u);

            bool saw_redundant_query = false;
            for (keel::usize i = 0u; i < 4u; ++i) {
                auto rx = server.try_recv();
                if (!rx.is_ok() || !rx.value().has_value()) break;
                if (static_cast<IdeMsgType>(rx.value().value().msg_type) == IdeMsgType::QueryFigureViewReq) {
                    saw_redundant_query = true;
                }
            }
            CHECK(!saw_redundant_query);
            sess.stop();
        }
    }

    // ── Scenario 44: Deterministic raise-serial auto-open ignores drawnow updates & honors figure(h) ──
    {
        keel::println("[TEST] Scenario 44: Raise-serial autoOpenNewFigures semantics...");
        auto pair_res = keel::ipc::IpcChannel::create_pair({.magic = kIdeMagic});
        CHECK(pair_res.is_ok());
        if (pair_res.is_ok()) {
            keel::ipc::IpcChannel server = keel::move(pair_res.value().second);
            keel::ipc::IpcChannel client = keel::move(pair_res.value().first);

            IdeApp a_app;
            guikit::TestDriver a_drv({1280.0f, 800.0f});
            a_drv.Mount([&](guikit::Context& ui) {
                a_app.render(ui, nullptr, "Headless Test");
            }, 2u);

            a_app.session().attachChannel(keel::move(client));
            a_app.setFiguresMode(IdeSurfaceMode::ModalDialog);
            a_app.setAutoOpenFigures(true);

            auto pushList = [&](keel::u64 scene_gen,
                                keel::i32 cur_id,
                                keel::u64 raise_serial,
                                keel::i32 raised_id,
                                keel::ArrayRef<keel::i32> fig_ids,
                                bool force_show = false) {
                FigureListResponse fl;
                fl.scene_generation = scene_gen;
                fl.current_figure_id = cur_id;
                fl.figure_raise_serial = raise_serial;
                fl.raised_figure_id = raised_id;
                fl.raised_force_show = force_show;
                for (keel::usize i = 0u; i < fig_ids.size(); ++i) {
                    WireFigureSummary ws;
                    ws.node_id = fig_ids[i];
                    ws.number = keel::as<keel::i32>(i + 1u);
                    ws.generation = scene_gen;
                    ws.visible = true;
                    ws.axes_count = 2u;
                    ws.display_title = keel::format("Figure {}", i + 1u);
                    fl.figures.push_back(keel::move(ws));
                }
                auto flf = encode_figure_list_resp(0u, fl);
                CHECK(flf.is_ok() && server.send(flf.value()).is_ok());
            };

            // 1. New Figure 101 raised (raise_serial=1) -> modal auto-opens on 101.
            const keel::i32 figs1[] = {101};
            pushList(1u, 101, 1u, 101, keel::ArrayRef<keel::i32>(figs1, 1u));
            a_drv.Settle(2u);
            CHECK(a_app.figuresModal().isOpen());
            CHECK(a_app.figuresModal().view().activeFigureId() == 101);

            // 2. drawnow updates (raise_serial still 1) must NOT reset focused subplot.
            a_app.figuresModal().view().focusSubplot(202);
            pushList(2u, 101, 1u, 101, keel::ArrayRef<keel::i32>(figs1, 1u));
            a_drv.Settle(2u);
            CHECK(a_app.figuresModal().isOpen());
            CHECK(a_app.figuresModal().view().focusedAxesId() == 202);

            // 3. User closes modal -> drawnow updates (raise_serial still 1) must NOT reopen it.
            a_app.figuresModal().close();
            a_drv.Settle(2u);
            CHECK(!a_app.figuresModal().isOpen());
            pushList(3u, 101, 1u, 101, keel::ArrayRef<keel::i32>(figs1, 1u));
            pushList(4u, 101, 1u, 101, keel::ArrayRef<keel::i32>(figs1, 1u));
            a_drv.Settle(2u);
            CHECK(!a_app.figuresModal().isOpen());

            // 4. Explicit figure(101) / shg re-raises existing Figure 101 (raise_serial=2) -> modal re-opens!
            pushList(5u, 101, 2u, 101, keel::ArrayRef<keel::i32>(figs1, 1u));
            a_drv.Settle(2u);
            CHECK(a_app.figuresModal().isOpen());
            CHECK(a_app.figuresModal().view().activeFigureId() == 101);

            // 5. New Figure 102 is created & raised (raise_serial=3) -> modal switches to 102.
            const keel::i32 figs2[] = {101, 102};
            pushList(6u, 102, 3u, 102, keel::ArrayRef<keel::i32>(figs2, 2u));
            a_drv.Settle(2u);
            CHECK(a_app.figuresModal().isOpen());
            CHECK(a_app.figuresModal().view().activeFigureId() == 102);

            // 6. Auto-open OFF: closed modal stays closed on figure(101), opens on shg (force_show=true),
            //    and already-open modal still switches to figure(102).
            a_app.figuresModal().close();
            a_app.setAutoOpenFigures(false);
            a_drv.Settle(2u);
            CHECK(!a_app.figuresModal().isOpen());

            pushList(7u, 101, 4u, 101, keel::ArrayRef<keel::i32>(figs2, 2u), /*force_show=*/false);
            a_drv.Settle(2u);
            CHECK(!a_app.figuresModal().isOpen());

            pushList(8u, 101, 5u, 101, keel::ArrayRef<keel::i32>(figs2, 2u), /*force_show=*/true);
            a_drv.Settle(2u);
            CHECK(a_app.figuresModal().isOpen());
            CHECK(a_app.figuresModal().view().activeFigureId() == 101);

            pushList(9u, 102, 6u, 102, keel::ArrayRef<keel::i32>(figs2, 2u), /*force_show=*/false);
            a_drv.Settle(2u);
            CHECK(a_app.figuresModal().isOpen());
            CHECK(a_app.figuresModal().view().activeFigureId() == 102);

            // 7. Focused subplot cleanly clears when clf replaces subplots with new axes NodeIds.
            auto pushTwoAxesView = [&](keel::i32 fig_id, keel::u64 gen, keel::i32 id_a, keel::i32 id_b) {
                FigureViewResponse vr;
                vr.ok = true;
                vr.fig_node_id = fig_id;
                vr.fig_number = 2;
                vr.scene_generation = gen;
                WireAxesData ax_a; ax_a.node_id = id_a; ax_a.pos_left = 0.1; ax_a.pos_bottom = 0.55; ax_a.pos_width = 0.8; ax_a.pos_height = 0.35;
                WireAxesData ax_b; ax_b.node_id = id_b; ax_b.pos_left = 0.1; ax_b.pos_bottom = 0.1;  ax_b.pos_width = 0.8; ax_b.pos_height = 0.35;
                vr.axes.push_back(keel::move(ax_a));
                vr.axes.push_back(keel::move(ax_b));
                auto vrf = encode_figure_view_resp(0u, vr);
                CHECK(vrf.is_ok() && server.send(vrf.value()).is_ok());
            };
            pushTwoAxesView(102, 9u, 201, 202);
            a_drv.Settle(2u);
            a_app.figuresModal().view().focusSubplot(202);
            CHECK(a_app.figuresModal().view().isSubplotFocused());
            CHECK(a_app.figuresModal().view().focusedAxesId() == 202);

            pushTwoAxesView(102, 10u, 301, 302);
            pushList(10u, 102, 6u, 102, keel::ArrayRef<keel::i32>(figs2, 2u), /*force_show=*/false);
            a_drv.Settle(3u);
            CHECK(!a_app.figuresModal().view().isSubplotFocused());
            CHECK(a_app.figuresModal().view().focusedAxesId() == -1);

            a_app.figuresModal().close();
            a_app.session().stop();
        }
    }

    // ── Scenario 45: Subplot colorbar outer-slot alignment & tiledlayout decoration stacking ──
    {
        keel::println("[TEST] Scenario 45: Subplot colorbar outer-slot alignment and stacking...");
        IdeApp l_app;
        CHECK(l_app.startEngine(numkit_exe.as_ref()));
        guikit::TestDriver l_drv({1280.0f, 800.0f});
        l_drv.Mount([&](guikit::Context& ui) {
            l_app.render(ui, nullptr, "Headless Test");
        }, 2u);
        CHECK(pumpUntil(l_drv, l_app, [&]() { return l_app.session().isConnected(); }, 8000ULL));
        l_app.setAutoOpenFigures(false);

        // 1. subplot(2,1,1) + subplot(2,1,2) with colorbar on a wide 1000x650 canvas
        keel::discard(l_app.session().eval(
            "close all force; figure(1); "
            "subplot(2,1,1); plot(1:8, 1:8); "
            "subplot(2,1,2); imagesc(eye(8)); colorbar;", true));
        CHECK(pumpUntil(l_drv, l_app, [&]() {
            return !l_app.session().isBusy() && !l_app.session().figures().empty();
        }, 8000ULL));
        const keel::i32 fid = l_app.session().figures()[0u].node_id;
        bool view_ready = false;
        FigureViewResponse wire_view{};
        FigureViewRequest vreq;
        vreq.fig_node_id = fid;
        vreq.viewport_w_px = 1000u;
        vreq.viewport_h_px = 650u;
        keel::discard(l_app.session().queryFigureView(vreq, [&](keel::u32, bool ok, FigureViewResponse r, keel::StringRef) {
            if (ok) {
                wire_view = keel::move(r);
                view_ready = true;
            }
        }));
        CHECK(pumpUntil(l_drv, l_app, [&]() { return view_ready; }, 8000ULL));
        CHECK(wire_view.axes.size() == 2u);
        if (wire_view.axes.size() == 2u) {
            keel::Arena arena(128u * 1024u);
            const guikit::plot::FigureSceneView scene = EngineFigureHost::projectWireFigure(wire_view, arena);
            CHECK(scene.axes.size() == 2u);
            keel::Array<guikit::plot::AxesInteractiveState> ist;
            guikit::Rect st_rect{};
            keel::Array<guikit::plot::ResolvedAxesBox> boxes;
            guikit::plot::AxesLayout::ComputeFigureLayout(
                scene, ist.as_ref(), guikit::Rect(0.0f, 0.0f, 1000.0f, 650.0f), nullptr, st_rect, boxes, -1);
            CHECK(boxes.size() == 2u);
            const keel::usize top_i = (boxes[0u].plotRect.y < boxes[1u].plotRect.y) ? 0u : 1u;
            const keel::usize bot_i = 1u - top_i;
            CHECK(scene.axes[bot_i].posIsOuterSlot);
            CHECK(keel::abs(boxes[top_i].plotRect.x - boxes[bot_i].plotRect.x) <= 1.0f);
            CHECK(boxes[bot_i].hasColorbar);
            CHECK(keel::abs(boxes[bot_i].colorbarRect.Right() - boxes[top_i].plotRect.Right()) <= 1.0f);
        }

        // 2. tiledlayout with simultaneous colorbar + eastoutside legend: posIsOuterSlot == false & no overlap
        keel::discard(l_app.session().eval(
            "figure(1); clf; tiledlayout(2, 1); "
            "nexttile; plot(1:5, 1:5); "
            "nexttile; imagesc(eye(4)); hold on; plot(1:4, 1:4); colorbar; legend('s', 'Location', 'eastoutside');", true));
        CHECK(pumpUntil(l_drv, l_app, [&]() { return !l_app.session().isBusy(); }, 8000ULL));
        view_ready = false;
        keel::discard(l_app.session().queryFigureView(vreq, [&](keel::u32, bool ok, FigureViewResponse r, keel::StringRef) {
            if (ok) {
                wire_view = keel::move(r);
                view_ready = true;
            }
        }));
        CHECK(pumpUntil(l_drv, l_app, [&]() { return view_ready; }, 8000ULL));
        if (wire_view.axes.size() == 2u) {
            keel::Arena arena(128u * 1024u);
            const guikit::plot::FigureSceneView scene = EngineFigureHost::projectWireFigure(wire_view, arena);
            keel::Array<guikit::plot::AxesInteractiveState> ist;
            guikit::Rect st_rect{};
            keel::Array<guikit::plot::ResolvedAxesBox> boxes;
            guikit::plot::AxesLayout::ComputeFigureLayout(
                scene, ist.as_ref(), guikit::Rect(0.0f, 0.0f, 1000.0f, 650.0f), nullptr, st_rect, boxes, -1);
            CHECK(boxes.size() == 2u);
            const keel::usize bot_i = (boxes[0u].plotRect.y > boxes[1u].plotRect.y) ? 0u : 1u;
            CHECK(!scene.axes[bot_i].posIsOuterSlot);
            CHECK(boxes[bot_i].hasColorbar && boxes[bot_i].hasLegend);
            CHECK(!boxes[bot_i].colorbarRect.Intersects(boxes[bot_i].legendRect));
        }
        l_app.session().stop();
    }

    // ── Scenario 46: Unified Data & Signal Inspector (`file://`, `.nde`, `.mat`, `.wav` E2E) ──
    {
        keel::println("[TEST] Scenario 46: Unified Data & Signal Inspector (file://, .nde, .mat, .wav)...");

        // 1. Canonical formatInspectTargetTitle / parseInspectExpressionPath round-trips across all 6 StepKinds
        {
            keel::Array<InspectStep> path;
            path.push_back(InspectStep{StepKind::ChildNode, 0u, keel::String::from("Public")});
            path.push_back(InspectStep{StepKind::ChildNode, 0u, keel::String::from("Setup")});
            path.push_back(InspectStep{StepKind::DecodedView, 0u, keel::String::from("Setup")});
            path.push_back(InspectStep{StepKind::Attribute, 0u, keel::String::from("unit")});
            path.push_back(InspectStep{StepKind::Field, 0u, keel::String::from("groups")});
            path.push_back(InspectStep{StepKind::CellElem, 1u, {}});
            path.push_back(InspectStep{StepKind::Field, 0u, keel::String::from("datasets")});
            path.push_back(InspectStep{StepKind::StructElem, 0u, {}});
            const InspectRoot root = InspectRoot::dataFile("C:\\Data\\my file;v1%2.nde");
            const keel::String canon = formatInspectTargetTitle(root, path.as_ref());
            CHECK(canon == "file://C:/Data/my file;v1%2.nde#/Public/Setup$Setup@unit.groups{2}.datasets(1)");

            InspectRoot parsed_root;
            keel::Array<InspectStep> parsed_path;
            CHECK(parseInspectExpressionPath(canon.as_ref(), parsed_root, parsed_path));
            CHECK(parsed_root.isDataFile());
            CHECK(parsed_root.target == "C:/Data/my file;v1%2.nde");
            CHECK(parsed_path.size() == path.size());
            CHECK(formatInspectTargetTitle(parsed_root, parsed_path.as_ref()) == canon);

            // MAT variable inside file:// root
            keel::Array<InspectStep> mat_steps;
            mat_steps.push_back(InspectStep{StepKind::Field, 0u, keel::String::from("S")});
            mat_steps.push_back(InspectStep{StepKind::Field, 0u, keel::String::from("arr")});
            mat_steps.push_back(InspectStep{StepKind::StructElem, 1u, {}});
            const InspectRoot mat_root = InspectRoot::dataFile("C:/Data/sample.mat");
            const keel::String mat_canon = formatInspectTargetTitle(mat_root, mat_steps.as_ref());
            CHECK(mat_canon == "file://C:/Data/sample.mat#S.arr(2)");
            InspectRoot mat_parsed_root;
            keel::Array<InspectStep> mat_parsed_steps;
            CHECK(parseInspectExpressionPath(mat_canon.as_ref(), mat_parsed_root, mat_parsed_steps));
            CHECK(mat_parsed_root == mat_root);
            CHECK(mat_parsed_steps.size() == 3u);

            // Lossless encodeInspectPath / decodeInspectPath across all StepKinds with `;` and `%`
            keel::Array<InspectStep> enc_test = keel::Array<InspectStep>();
            enc_test.push_back(InspectStep{StepKind::ChildNode, 0u, keel::String::from("a;b%c")});
            enc_test.push_back(InspectStep{StepKind::Attribute, 0u, keel::String::from("u;v")});
            enc_test.push_back(InspectStep{StepKind::DecodedView, 0u, keel::String::from("Setup")});
            enc_test.push_back(InspectStep{StepKind::Field, 0u, keel::String::from("fld")});
            enc_test.push_back(InspectStep{StepKind::StructElem, 2u, {}});
            enc_test.push_back(InspectStep{StepKind::CellElem, 4u, {}});
            const keel::Array<InspectStep> dec_test = decodeInspectPath(encodeInspectPath(enc_test.as_ref()).as_ref());
            CHECK(dec_test.size() == enc_test.size());
            if (dec_test.size() == enc_test.size()) {
                CHECK(dec_test[0u].kind == StepKind::ChildNode && dec_test[0u].field_name == "a;b%c");
                CHECK(dec_test[1u].kind == StepKind::Attribute && dec_test[1u].field_name == "u;v");
                CHECK(dec_test[2u].kind == StepKind::DecodedView && dec_test[2u].field_name == "Setup");
                CHECK(dec_test[3u].kind == StepKind::Field && dec_test[3u].field_name == "fld");
                CHECK(dec_test[4u].kind == StepKind::StructElem && dec_test[4u].index == 2u);
                CHECK(dec_test[5u].kind == StepKind::CellElem && dec_test[5u].index == 4u);
            }
        }

        // 2. Live E2E openFile & format discovery across `.nde`, `.mat`, and 2-channel PCM `.wav`
        auto tmp_dir_res = keel::fs_create_temp_dir("numkit_ide_unified_insp_");
        CHECK(tmp_dir_res.is_ok());
        const keel::String tmp_dir = keel::path_normalize(tmp_dir_res.value());
        const keel::String nde_path = keel::path_normalize(keel::path_join(tmp_dir.as_ref(), "demo.nde"));
        const keel::String mat_path = keel::path_normalize(keel::path_join(tmp_dir.as_ref(), "sample.mat"));
        const keel::String wav_path = keel::path_normalize(keel::path_join(tmp_dir.as_ref(), "stereo_test.wav"));

        // Build deterministic 2-channel 48 kHz 16-bit PCM WAV (2048 frames: 1 kHz on L, 4 kHz on R)
        {
            constexpr keel::u32 kFrames = 2048u;
            constexpr keel::u32 kCh = 2u;
            constexpr keel::u32 kRate = 48000u;
            constexpr keel::u32 kDataBytes = kFrames * kCh * 2u;
            keel::Array<keel::u8> wav;
            wav.reserve(44u + kDataBytes);
            auto pushTag = [&](const char (&tag)[5]) {
                for (keel::usize i = 0u; i < 4u; ++i) wav.push_back(keel::as<keel::u8>(tag[i]));
            };
            auto pushU16 = [&](keel::u16 v) {
                wav.push_back(keel::as<keel::u8>(v & 0xFFu));
                wav.push_back(keel::as<keel::u8>((v >> 8u) & 0xFFu));
            };
            auto pushU32 = [&](keel::u32 v) {
                wav.push_back(keel::as<keel::u8>(v & 0xFFu));
                wav.push_back(keel::as<keel::u8>((v >> 8u) & 0xFFu));
                wav.push_back(keel::as<keel::u8>((v >> 16u) & 0xFFu));
                wav.push_back(keel::as<keel::u8>((v >> 24u) & 0xFFu));
            };
            pushTag("RIFF");
            pushU32(36u + kDataBytes);
            pushTag("WAVE");
            pushTag("fmt ");
            pushU32(16u);
            pushU16(1u); // PCM
            pushU16(keel::as<keel::u16>(kCh));
            pushU32(kRate);
            pushU32(kRate * kCh * 2u);
            pushU16(keel::as<keel::u16>(kCh * 2u));
            pushU16(16u);
            pushTag("data");
            pushU32(kDataBytes);
            constexpr keel::f64 kTwoPi = 6.28318530717958647692;
            for (keel::u32 f = 0u; f < kFrames; ++f) {
                const keel::f64 t = keel::as<keel::f64>(f) / keel::as<keel::f64>(kRate);
                const keel::i16 s_l = keel::as<keel::i16>(18000.0 * keel::sin(kTwoPi * 1000.0 * t));
                const keel::i16 s_r = keel::as<keel::i16>(14000.0 * keel::sin(kTwoPi * 4000.0 * t));
                pushU16(keel::as<keel::u16>(s_l));
                pushU16(keel::as<keel::u16>(s_r));
            }
            CHECK(keel::fs_write_file(wav_path.as_ref(), wav.as_ref()).is_ok());
        }

        IdeApp h_app;
        CHECK(h_app.startEngine(numkit_exe.as_ref()));
        h_app.setWorkspaceMode(IdeSurfaceMode::ModalDialog);
        guikit::TestDriver h_drv({1280.0f, 800.0f});
        h_drv.Mount([&](guikit::Context& ui) {
            h_app.render(ui, nullptr, "Headless Test");
        }, 2u);
        CHECK(pumpUntil(h_drv, h_app, [&]() {
            return h_app.session().isConnected() && !h_app.session().dataFormats().empty();
        }, 8000ULL));

        // Verify dynamic data format table & wildcard dialog patterns reported by engine worker
        CHECK(h_app.session().isInspectableDataFile("a.nde"));
        CHECK(h_app.session().isInspectableDataFile("a.H5"));
        CHECK(h_app.session().isInspectableDataFile("a.hdf5"));
        CHECK(h_app.session().isInspectableDataFile("a.mat"));
        CHECK(h_app.session().isInspectableDataFile("a.wav"));
        CHECK(h_app.session().isInspectableDataFile("a.flac"));
        CHECK(h_app.session().isInspectableDataFile("a.mp3"));
        CHECK(!h_app.session().isInspectableDataFile("a.m"));
        {
            const keel::String cont_pat = h_app.session().buildDataFormatsWildcardPattern(
                WireDataFormatCategory::Container
            );
            const keel::String sig_pat = h_app.session().buildDataFormatsWildcardPattern(
                WireDataFormatCategory::Signal
            );
            CHECK(cont_pat.contains("*.mat") && cont_pat.contains("*.nde") && !cont_pat.contains("*.wav"));
            CHECK(sig_pat.contains("*.wav") && sig_pat.contains("*.flac") && !sig_pat.contains("*.mat"));
        }

        keel::discard(h_app.session().eval(
            keel::format(
                "h5create('{}', '/Public/Sig', [4 3], 'Datatype', 'double'); "
                "h5write('{}', '/Public/Sig', ones(4, 3)); "
                "MatA = reshape(1:12, 3, 4); MatS = struct('gain', 2.5); "
                "save('{}', 'MatA', 'MatS'); clear MatA MatS;",
                nde_path, nde_path, mat_path
            ).as_ref(),
            true
        ));
        CHECK(pumpUntil(h_drv, h_app, [&]() { return !h_app.session().isBusy(); }, 8000ULL));

        // 2a. Open `.nde` -> opens InspectorModal with "Inspector — demo.nde", clean "Public" entry (no '/'), no fake Workspace crumb
        CHECK(h_app.openFile(nde_path.as_ref()));
        CHECK(h_app.inspectorModal().isOpen());
        CHECK(pumpUntil(h_drv, h_app, [&]() {
            return h_drv.Exists("Inspector \xE2\x80\x94 demo.nde") && h_drv.Exists("Public");
        }, 8000ULL));
        CHECK(!h_drv.Exists("/Public"));
        CHECK(h_drv.Exists("demo.nde"));
        CHECK(h_drv.Exists("Load to Workspace"));
        CHECK(h_drv.Exists("Sort: Name"));
        CHECK(!h_drv.Exists("Sort: Field"));

        // 2b. Open `.mat` -> streaming TOC lists `MatA` & `MatS` without loading into Workspace; "Load All to Workspace" imports them!
        CHECK(h_app.openFile(mat_path.as_ref()));
        CHECK(pumpUntil(h_drv, h_app, [&]() {
            return h_drv.Exists("Inspector \xE2\x80\x94 sample.mat") &&
                   h_drv.Exists("MatA") && h_drv.Exists("MatS");
        }, 8000ULL));
        CHECK(h_drv.Exists("Sort: Variable"));
        CHECK(h_drv.Exists("Load All to Workspace"));
        {
            const auto ws_before = h_app.session().workspace();
            bool polluted = false;
            for (keel::usize i = 0u; i < ws_before.size(); ++i) {
                if (ws_before[i].name == "MatA" || ws_before[i].name == "MatS") polluted = true;
            }
            CHECK(!polluted);
        }
        CHECK(h_drv.Click("Load All to Workspace"));
        CHECK(pumpUntil(h_drv, h_app, [&]() {
            bool has_a = false;
            bool has_s = false;
            const auto ws = h_app.session().workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "MatA") has_a = true;
                if (ws[i].name == "MatS") has_s = true;
            }
            return has_a && has_s;
        }, 8000ULL));

        // 2c. Open 2-channel `.wav` -> opens SignalInspectorView ("Inspector — stereo_test.wav"), renders channel selector + Split/Samples + Load without clipping!
        CHECK(h_app.openFile(wav_path.as_ref()));
        CHECK(pumpUntil(h_drv, h_app, [&]() {
            const InspectorDocument* doc = h_app.inspectorModal().activeDocument();
            return doc && doc->has_data &&
                   doc->inspect_data.node_kind == InspectNodeKind::Signal &&
                   h_drv.Exists("Inspector \xE2\x80\x94 stereo_test.wav") &&
                   (h_drv.Exists("All Stacked") || h_drv.Exists("All Ch")) &&
                   (h_drv.Exists("Load to Workspace") || h_drv.Exists("Load")) &&
                   h_drv.Exists("Split") &&
                   h_drv.Exists("Samples");
        }, 8000ULL));
        // Switch SignalInspectorView to Samples grid and verify 2048x2 samples table renders, then back to Split
        CHECK(h_drv.Click("Samples"));
        CHECK(pumpUntil(h_drv, h_app, [&]() {
            return h_drv.ContainsText("2048x2");
        }, 8000ULL));
        CHECK(h_drv.Click("Split"));
        h_drv.Settle(3u);

        // Import audio signal into Workspace via RPC -> creates `stereo_test` (2048x2) and `stereo_test_Fs` (48000)
        // WITHOUT invalidating `DataFile` content generation or dropping the loaded signal window!
        const keel::u64 file_gen_before = h_app.session().inspectTargetGeneration(
            InspectRoot::dataFile(wav_path.as_ref())
        );
        const keel::u64 ws_gen_before = h_app.session().workspaceGeneration();
        bool wav_import_ok = false;
        ImportInspectedNodeRequest wav_imp{};
        wav_imp.root = InspectRoot::dataFile(wav_path.as_ref());
        keel::discard(h_app.session().importInspectedNode(wav_imp, [&](keel::u32, ImportInspectedNodeResponse ir) {
            wav_import_ok = ir.ok && ir.imported_vars.size() == 2u;
        }));
        CHECK(pumpUntil(h_drv, h_app, [&]() {
            if (!wav_import_ok) return false;
            bool has_sig = false;
            bool has_fs = false;
            const auto ws = h_app.session().workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "stereo_test") has_sig = true;
                if (ws[i].name == "stereo_test_Fs" && ws[i].preview == "48000") has_fs = true;
            }
            return has_sig && has_fs;
        }, 8000ULL));
        CHECK(h_app.session().workspaceGeneration() > ws_gen_before);
        CHECK(h_app.session().inspectTargetGeneration(InspectRoot::dataFile(wav_path.as_ref())) == file_gen_before);
        if (const InspectorDocument* doc = h_app.inspectorModal().activeDocument()) {
            CHECK(doc->signal_view.hasLoadedWindow());
        }

        // Verify SignalInspectorSettings persist across switching files (`demo.nde` -> `stereo_test.wav`) & JSON round-trip
        {
            const SignalInspectorSettings custom_sig{
                .display_mode = SignalInspectorMode::Spectrogram,
                .fft_size = 4096u,
                .fft_window = guikit::FftWindowType::BlackmanHarris,
                .freq_scale = guikit::FrequencyScale::Logarithmic,
                .amp_scale = guikit::AmplitudeScale::Linear,
                .colormap = guikit::Colormap::Viridis,
                .split_ratio = 0.62f
            };
            h_app.inspectorModal().view().setSignalSettings(custom_sig);
            CHECK(h_app.openFile(nde_path.as_ref()));
            h_drv.Settle(2u);
            CHECK(h_app.openFile(wav_path.as_ref()));
            h_drv.Settle(2u);
            if (const InspectorDocument* doc = h_app.inspectorModal().activeDocument()) {
                CHECK(doc->signal_view.settings() == custom_sig);
            }
            const IdeSessionState sig_snap = h_app.captureSessionState(nullptr);
            CHECK(sig_snap.inspector_signal == custom_sig);
            IdeSessionState sig_parsed{};
            CHECK(parseIdeSessionJson(serializeIdeSessionJson(sig_snap).as_ref(), sig_parsed));
            CHECK(sig_parsed.inspector_signal == custom_sig);
        }

        h_app.inspectorModal().close();
        h_app.session().stop();
        keel::discard(keel::fs_remove_all(tmp_dir.as_ref()));
    }

    // ── Test 47: Commander theme parity for workbench modals (`ModalRole::Window`) ──
    {
        struct DrawnRectEntry {
            guikit::Rect rect{};
            guikit::Color color{};
        };
        struct RectSpyCanvas final : public guikit::NullCanvas {
            keel::Array<DrawnRectEntry> rects{};
            void DrawRect(guikit::Rect r, guikit::Color c) override {
                rects.push_back(DrawnRectEntry{r, c});
                guikit::NullCanvas::DrawRect(r, c);
            }
            void DrawRoundRect(guikit::Rect r, keel::f32 rad, guikit::Color fill, guikit::Color stroke, keel::f32 sw) override {
                if (fill.a > 0u) {
                    rects.push_back(DrawnRectEntry{r, fill});
                }
                guikit::NullCanvas::DrawRoundRect(r, rad, fill, stroke, sw);
            }
        };

        IdeApp c_app;
        c_app.setWorkspaceMode(IdeSurfaceMode::ModalDialog);
        guikit::Context c_ui;
        const guikit::UiTheme cmd_theme = guikit::UiTheme::Commander();
        c_ui.SetTheme(cmd_theme);
        RectSpyCanvas c_spy;
        c_app.workspaceModal().openWorkspace();

        bool modal_role_window = false;
        for (keel::i32 frame = 0; frame < 3; ++frame) {
            c_spy.rects.clear();
            c_ui.InvalidateAll();
            c_ui.BeginFrame({1280.0f, 800.0f}, 1.0f);
            const ModalSurfaceFrame mf = prepareModalSurfaceFrame(c_ui, true, false, false);
            modal_role_window = (mf.modal_opts.role == guikit::ModalRole::Window);
            c_app.render(c_ui, nullptr, "Headless Commander");
            c_ui.EndFrame(c_spy);
        }
        CHECK(modal_role_window);

        bool saw_blue_window = false;
        bool saw_gray_overlay = false;
        for (keel::usize i = 0u; i < c_spy.rects.size(); ++i) {
            const DrawnRectEntry& dr = c_spy.rects[i];
            if (dr.rect.w >= 600.0f && dr.rect.h >= 400.0f) {
                if (dr.color == cmd_theme.palette.surface) {
                    saw_blue_window = true;
                }
                if (cmd_theme.overlayPalette.has_value() && dr.color == cmd_theme.overlayPalette->surface) {
                    saw_gray_overlay = true;
                }
            }
        }
        CHECK(saw_blue_window);
        CHECK(!saw_gray_overlay);
        c_app.workspaceModal().close();
    }

    // ── Test 48: FiguresGallery toolbar "Close All" & accordion close in docked Figures panel ──
    {
        guikit::TestDriver f_drv({1800.0f, 900.0f});
        IdeApp f_app;
        f_drv.Mount([&](guikit::Context& ui) {
            f_app.render(ui, nullptr, "Headless Figures Close");
        });
        f_drv.Settle(3u);

        CHECK(f_app.startEngine(numkit_exe.as_ref()));
        CHECK(pumpUntil(f_drv, f_app, [&]() { return f_app.session().isConnected(); }, 10000ULL));

        keel::discard(f_app.session().eval("figure(1); plot(1:4); figure(2); plot(4:-1:1); figure(3); plot([1 3 2 4]);", true));
        CHECK(pumpUntil(f_drv, f_app, [&]() { return !f_app.session().isBusy() && f_app.session().figures().size() == 3u; }, 10000ULL));
        f_drv.Settle(4u);

        // 1. Close figure 1 individually via its accordion trailing [x] button over IPC.
        const keel::i32 fid1 = f_app.session().figures()[0u].node_id;
        const guikit::Rect h1 = f_app.figuresPanel().headerRect(fid1);
        CHECK(h1.w > 100.0f && h1.h > 10.0f);
        f_drv.Click({h1.Right() - 14.0f, h1.Center().y});
        CHECK(pumpUntil(f_drv, f_app, [&]() { return f_app.session().figures().size() == 2u; }, 10000ULL));
        bool fid1_still_present = false;
        for (const auto& fs : f_app.session().figures()) {
            if (fs.node_id == fid1) fid1_still_present = true;
        }
        CHECK(!fid1_still_present);
        f_drv.Settle(3u);

        // 2. Close all remaining figures via the toolbar "Close All" button over IPC.
        CHECK(f_drv.Exists("Close All"));
        const guikit::Rect close_all_r = f_drv.GetBounds("Close All");
        CHECK(close_all_r.w > 20.0f && close_all_r.Right() <= 1800.0f);

        CHECK(f_drv.Click("Close All"));
        CHECK(pumpUntil(f_drv, f_app, [&]() { return f_app.session().figures().empty(); }, 10000ULL));
        f_drv.Settle(3u);
        CHECK(f_drv.Exists("No open figures"));

        f_app.session().stop();
    }

    // ── Test 49: Symmetric 2x2 subplot widths & progressive LOD over live IPC ──
    {
        guikit::TestDriver s_drv({1280.0f, 800.0f});
        IdeApp s_app;
        s_drv.Mount([&](guikit::Context& ui) {
            s_app.render(ui, nullptr, "Headless Subplot Grid");
        });
        s_drv.Settle(2u);

        CHECK(s_app.startEngine(numkit_exe.as_ref()));
        CHECK(pumpUntil(s_drv, s_app, [&]() { return s_app.session().isConnected(); }, 10000ULL));

        keel::discard(s_app.session().eval(
            "figure(1); clf; "
            "subplot(2,2,1); imagesc(magic(6)); colorbar; title('GR-1 - C-Scan (max=199.2 Percent)'); xlabel('Scan U (mm)'); ylabel('Lateral V (mm)'); "
            "subplot(2,2,2); imagesc(magic(6)); colorbar; title('B/S-Scan @ U=600.0 (idx 136)'); xlabel('Lateral V (mm)'); ylabel('Time (us)'); "
            "subplot(2,2,3); imagesc(magic(6)); colorbar; title('D-Scan @ Lateral V (mm)=62.4 (idx 15)'); xlabel('Scan U (mm)'); ylabel('Time (us)'); "
            "subplot(2,2,4); plot(1:6, [1 4 2 5 3 6]); title('Long Sample Title - Peak A-Scan'); xlabel('Time (us)'); ylabel('Amplitude (Percent)');",
            true
        ));
        CHECK(pumpUntil(s_drv, s_app, [&]() { return !s_app.session().isBusy() && s_app.session().figures().size() == 1u; }, 10000ULL));

        const keel::i32 fig_id = s_app.session().figures()[0u].node_id;
        FigureViewRequest vreq;
        vreq.fig_node_id = fig_id;
        vreq.viewport_w_px = 700u;
        vreq.viewport_h_px = 460u;
        FigureViewResponse wire_view;
        bool view_ready = false;
        keel::discard(s_app.session().queryFigureView(vreq, [&](keel::u32, bool ok, FigureViewResponse r, keel::StringRef) {
            if (ok) {
                wire_view = keel::move(r);
                view_ready = true;
            }
        }));
        CHECK(pumpUntil(s_drv, s_app, [&]() { return view_ready; }, 8000ULL));
        CHECK(wire_view.axes.size() == 4u);
        if (wire_view.axes.size() == 4u) {
            keel::Arena arena(256u * 1024u);
            const guikit::plot::FigureSceneView scene = EngineFigureHost::projectWireFigure(wire_view, arena);
            keel::Array<guikit::plot::AxesInteractiveState> ist;
            guikit::Rect st_rect{};
            keel::Array<guikit::plot::ResolvedAxesBox> boxesFull, boxesTight;

            guikit::plot::AxesLayout::ComputeFigureLayout(
                scene, ist.as_ref(), guikit::Rect(0.0f, 0.0f, 700.0f, 460.0f), nullptr, st_rect, boxesFull, -1);
            CHECK(boxesFull.size() == 4u);
            CHECK(keel::abs(boxesFull[0u].plotRect.w - boxesFull[1u].plotRect.w) <= 1.0f);
            CHECK(keel::abs(boxesFull[0u].plotRect.w - boxesFull[2u].plotRect.w) <= 1.0f);
            CHECK(boxesFull[0u].hasColorbar && boxesFull[1u].hasColorbar && boxesFull[2u].hasColorbar);
            CHECK(keel::abs(boxesFull[3u].plotRect.Right() - boxesFull[1u].colorbarRect.Right()) <= 1.0f);

            guikit::plot::AxesLayout::ComputeFigureLayout(
                scene, ist.as_ref(), guikit::Rect(0.0f, 0.0f, 350.0f, 195.0f), nullptr, st_rect, boxesTight, -1);
            CHECK(boxesTight.size() == 4u);
            CHECK(keel::abs(boxesTight[0u].plotRect.w - boxesTight[1u].plotRect.w) <= 1.0f);
            CHECK(!boxesTight[0u].showAxisLabels && !boxesTight[3u].showAxisLabels);
            CHECK(boxesTight[0u].hasColorbar && boxesTight[1u].hasColorbar && boxesTight[2u].hasColorbar);
        }

        s_app.session().stop();
    }

    // ── Test 50: Linked audio waveform + log-frequency spectrogram pipeline ──
    {
        guikit::TestDriver a_drv({1280.0f, 800.0f});
        IdeApp a_app;
        a_drv.Mount([&](guikit::Context& ui) {
            a_app.render(ui, nullptr, "Headless Audio Spectrogram");
        });
        a_drv.Settle(2u);

        CHECK(a_app.startEngine(numkit_exe.as_ref()));
        CHECK(pumpUntil(a_drv, a_app, [&]() { return a_app.session().isConnected(); }, 10000ULL));

        // First verify direct linkaxes projection + eastoutside colorbar horizontal alignment
        keel::discard(a_app.session().eval(
            "figure(1); clf; "
            "ax1 = subplot(2,1,1); plot(linspace(0,10,200), sin(linspace(0,20,200))); ylabel('Amp'); "
            "ax2 = subplot(2,1,2); pcolor(linspace(0,10,50), logspace(log10(20),log10(20000),40), randn(40,50)); "
            "shading flat; set(ax2, 'YScale', 'log'); colorbar; xlabel('Time (s)'); ylabel('Hz'); "
            "linkaxes([ax1, ax2], 'x');",
            true
        ));
        CHECK(pumpUntil(a_drv, a_app, [&]() { return !a_app.session().isBusy() && a_app.session().figures().size() == 1u; }, 10000ULL));

        auto queryFig = [&](keel::i32 fid, FigureViewResponse& out_resp) -> bool {
            FigureViewRequest vreq;
            vreq.fig_node_id = fid;
            vreq.viewport_w_px = 1280u;
            vreq.viewport_h_px = 780u;
            bool ready = false;
            keel::discard(a_app.session().queryFigureView(vreq, [&](keel::u32, bool ok, FigureViewResponse r, keel::StringRef) {
                if (ok) { out_resp = keel::move(r); ready = true; }
            }));
            return pumpUntil(a_drv, a_app, [&]() { return ready; }, 10000ULL);
        };

        FigureViewResponse wire_link;
        CHECK(queryFig(a_app.session().figures()[0u].node_id, wire_link));
        CHECK(wire_link.axes.size() == 2u);
        if (wire_link.axes.size() == 2u) {
            const auto& wa0 = wire_link.axes[0u];
            const auto& wa1 = wire_link.axes[1u];
            CHECK(wa0.link_group_id >= 0 && wa0.link_group_id == wa1.link_group_id);
            CHECK(wa0.link_x && wa1.link_x && !wa0.link_y && !wa1.link_y);
            const bool a1IsLog = wa1.y_log || wa0.y_log;
            CHECK(a1IsLog);
            CHECK(wa0.colorbar_visible || wa1.colorbar_visible);
            keel::Arena arena(512u * 1024u);
            const guikit::plot::FigureSceneView scene = EngineFigureHost::projectWireFigure(wire_link, arena);
            keel::Array<guikit::plot::AxesInteractiveState> ist;
            guikit::Rect st_rect{};
            keel::Array<guikit::plot::ResolvedAxesBox> boxes;
            guikit::plot::AxesLayout::ComputeFigureLayout(
                scene, ist.as_ref(), guikit::Rect(0.0f, 0.0f, 1280.0f, 780.0f), nullptr, st_rect, boxes, -1);
            CHECK(boxes.size() == 2u);
            if (boxes.size() == 2u) {
                CHECK(keel::abs(boxes[0u].plotRect.x - boxes[1u].plotRect.x) <= 1.0f);
                CHECK(keel::abs(boxes[0u].plotRect.w - boxes[1u].plotRect.w) <= 1.0f);
            }
        }

        // Now execute examples/audio_waveform_spectrogram.m end-to-end when present
        const keel::StringRef test_dir = keel::path_dirname(__FILE__);
        keel::String demo_script = keel::path_normalize(
            keel::path_join(test_dir, "..", "examples", "audio_waveform_spectrogram.m").as_ref()
        );
        if (!keel::fs_exists(demo_script.as_ref())) {
            demo_script = keel::path_normalize(
                keel::path_join(
                    keel::path_join(test_dir, "..", "..", "..").as_ref(),
                    "examples",
                    "audio_waveform_spectrogram.m"
                ).as_ref()
            );
        }
        if (!keel::fs_exists(demo_script.as_ref())) {
            demo_script = keel::path_normalize(
                keel::path_join(
                    keel::path_join(test_dir, "..", "..", "bundle").as_ref(),
                    "examples",
                    "audio_waveform_spectrogram.m"
                ).as_ref()
            );
        }
        CHECK(keel::fs_exists(demo_script.as_ref()));
        if (keel::fs_exists(demo_script.as_ref())) {
            keel::discard(a_app.session().eval("close all;", true));
            CHECK(pumpUntil(a_drv, a_app, [&]() { return !a_app.session().isBusy() && a_app.session().figures().empty(); }, 10000ULL));
            auto demo_text = keel::fs_read_text(demo_script.as_ref());
            CHECK(demo_text.is_ok());
            if (demo_text.is_ok()) {
                const keel::String demo_dir = keel::String::from(keel::path_dirname(demo_script.as_ref()));
                keel::discard(a_app.session().eval(
                    demo_text.value().as_ref(),
                    false,
                    demo_dir.as_ref(),
                    demo_script.as_ref(),
                    false
                ));
                CHECK(pumpUntil(a_drv, a_app, [&]() { return !a_app.session().isBusy() && a_app.session().figures().size() == 1u; }, 45000ULL));

                FigureViewResponse demo_view;
                CHECK(queryFig(a_app.session().figures()[0u].node_id, demo_view));
                CHECK(demo_view.axes.size() == 2u);
                if (demo_view.axes.size() == 2u) {
                    const WireAxesData* waveAx = nullptr;
                    const WireAxesData* specAx = nullptr;
                    for (keel::usize i = 0u; i < demo_view.axes.size(); ++i) {
                        if (demo_view.axes[i].y_log) specAx = &demo_view.axes[i];
                        else waveAx = &demo_view.axes[i];
                    }
                    CHECK(waveAx != nullptr && specAx != nullptr);
                    if (waveAx != nullptr && specAx != nullptr) {
                        CHECK(waveAx->link_group_id >= 0 && waveAx->link_group_id == specAx->link_group_id);
                        CHECK(waveAx->link_x && specAx->link_x && !waveAx->link_y && !specAx->link_y);
                        CHECK(waveAx->series.size() >= 3u);
                        CHECK(specAx->colorbar_visible);
                        CHECK(specAx->colorbar_label == "Level (dBFS)");
                        CHECK(keel::abs(waveAx->auto_x_lo - specAx->auto_x_lo) <= 1e-9);
                        CHECK(keel::abs(waveAx->auto_x_hi - specAx->auto_x_hi) <= 1e-9);
                        bool foundSurf = false;
                        bool bass1to1 = false;
                        for (keel::usize si = 0u; si < specAx->series.size(); ++si) {
                            const WireSeriesData& s = specAx->series[si];
                            if (s.kind == WireChartKind::Surface) {
                                foundSurf = true;
                                CHECK(s.z.empty() && s.cdata.size() == keel::as<keel::usize>(s.grid_rows) * keel::as<keel::usize>(s.grid_cols));
                                if (s.y.size() >= 6u) {
                                    // Native bin spacing for 48 kHz / 4096 FFT is 11.71875 Hz
                                    const keel::f64 df = 48000.0 / 4096.0;
                                    bass1to1 = true;
                                    for (keel::usize r = 1u; r < 6u; ++r) {
                                        if (keel::abs((s.y[r] - s.y[r - 1u]) - df) > 1e-4) {
                                            bass1to1 = false;
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                        CHECK(foundSurf);
                        CHECK(bass1to1);

                        keel::Arena arena(1024u * 1024u);
                        const guikit::plot::FigureSceneView scene = EngineFigureHost::projectWireFigure(demo_view, arena);
                        keel::Array<guikit::plot::AxesInteractiveState> ist;
                        guikit::Rect st_rect{};
                        keel::Array<guikit::plot::ResolvedAxesBox> boxes;
                        guikit::plot::AxesLayout::ComputeFigureLayout(
                            scene, ist.as_ref(), guikit::Rect(0.0f, 0.0f, 1280.0f, 780.0f), nullptr, st_rect, boxes, -1);
                        CHECK(boxes.size() == 2u);
                        if (boxes.size() == 2u) {
                            CHECK(keel::abs(boxes[0u].plotRect.x - boxes[1u].plotRect.x) <= 1.0f);
                            CHECK(keel::abs(boxes[0u].plotRect.w - boxes[1u].plotRect.w) <= 1.0f);
                        }

                        // Verify zoom + ResetView on specAx restores unified XLim on BOTH linked subplots
                        const keel::i32 fig_id_demo = a_app.session().figures()[0u].node_id;
                        const keel::i32 spec_id = specAx->node_id;
                        FigureInteractRequest zreq;
                        zreq.kind = FigureInteractKind::SetLimits;
                        zreq.fig_node_id = fig_id_demo;
                        zreq.axes_node_id = spec_id;
                        zreq.has_xlim = true; zreq.x_lo = 3.0; zreq.x_hi = 5.0;
                        bool z_done = false;
                        keel::discard(a_app.session().figureInteract(zreq, [&](keel::u32, FigureInteractResponse) { z_done = true; }));
                        CHECK(pumpUntil(a_drv, a_app, [&]() { return z_done; }, 8000ULL));

                        FigureInteractRequest rreq;
                        rreq.kind = FigureInteractKind::ResetView;
                        rreq.fig_node_id = fig_id_demo;
                        rreq.axes_node_id = spec_id;
                        bool r_done = false;
                        keel::discard(a_app.session().figureInteract(rreq, [&](keel::u32, FigureInteractResponse) { r_done = true; }));
                        CHECK(pumpUntil(a_drv, a_app, [&]() { return r_done; }, 8000ULL));

                        FigureViewResponse reset_view;
                        CHECK(queryFig(fig_id_demo, reset_view));
                        if (reset_view.axes.size() == 2u) {
                            const auto& ra0 = reset_view.axes[0u];
                            const auto& ra1 = reset_view.axes[1u];
                            CHECK(keel::abs(ra0.x_lo - ra1.x_lo) <= 1e-6);
                            CHECK(keel::abs(ra0.x_hi - ra1.x_hi) <= 1e-6);
                            CHECK(ra0.x_lo <= 0.01 && ra0.x_hi >= 13.99);
                        }
                    }
                }
            }
        }

        a_app.session().stop();
    }

    // Embedded NumKit application icon asset check
    {
        const keel::StringRef icon_path = numkit::ide::appIconAssetPath();
        CHECK(!icon_path.empty());
        const auto asset = guikit::Assets::Find(icon_path);
        CHECK(asset.has_value() && !asset->Empty());
        if (asset.has_value() && !asset->Empty()) {
            keel::u32 icon_w = 0u;
            keel::u32 icon_h = 0u;
            keel::Array<keel::u32> icon_pixels;
            CHECK(guikit::DecodeImageFromMemory(asset->Bytes(), icon_w, icon_h, icon_pixels));
            CHECK(icon_w == 512u && icon_h == 512u && icon_pixels.size() == 512u * 512u);
        }

        const keel::StringRef mask_path = numkit::ide::appWordmarkMaskAssetPath();
        CHECK(!mask_path.empty());
        const auto mask_asset = guikit::Assets::Find(mask_path);
        CHECK(mask_asset.has_value() && !mask_asset->Empty());
        if (mask_asset.has_value() && !mask_asset->Empty()) {
            keel::u32 mask_w = 0u;
            keel::u32 mask_h = 0u;
            keel::Array<keel::u32> mask_pixels;
            CHECK(guikit::DecodeImageFromMemory(mask_asset->Bytes(), mask_w, mask_h, mask_pixels));
            CHECK(mask_w == 608u && mask_h == 150u && mask_pixels.size() == 608u * 150u);
            if (mask_w == 608u && mask_h == 150u && mask_pixels.size() == 608u * 150u) {
                CHECK((mask_pixels[0u] & 0xFF000000u) == 0u);
                CHECK((mask_pixels[mask_w - 1u] & 0xFF000000u) == 0u);
                CHECK((mask_pixels[(mask_h - 1u) * mask_w] & 0xFF000000u) == 0u);
                CHECK((mask_pixels[mask_h * mask_w - 1u] & 0xFF000000u) == 0u);
                bool left_solid = false;
                bool right_solid = false;
                for (keel::u32 y = 0u; y < mask_h; ++y) {
                    for (keel::u32 x = 0u; x < mask_w; ++x) {
                        if (mask_pixels[y * mask_w + x] == 0xFFFFFFFFu) {
                            if (x < mask_w / 2u) left_solid = true;
                            else right_solid = true;
                        }
                    }
                }
                CHECK(left_solid && right_solid);
            }
        }
    }

    // 51. Isolated Bidirectional VFS Delta Sync (UI <-> Worker over NKIP, including multi-chunk binary & delete)
    {
        auto ui_root_res = keel::fs_create_temp_dir("nk_vfs_ui_");
        auto wk_root_res = keel::fs_create_temp_dir("nk_vfs_wk_");
        CHECK(ui_root_res.is_ok() && wk_root_res.is_ok());
        if (ui_root_res.is_ok() && wk_root_res.is_ok()) {
            const keel::String ui_root = keel::path_normalize(ui_root_res.value().as_ref());
            const keel::String wk_root = keel::path_normalize(wk_root_res.value().as_ref());
            const keel::String ui_examples = keel::path_join(ui_root.as_ref(), "examples");
            const keel::String ui_ws_data = keel::path_join(ui_root.as_ref(), "workspace", "data");
            const keel::String wk_examples = keel::path_join(wk_root.as_ref(), "examples");
            const keel::String wk_ws_data = keel::path_join(wk_root.as_ref(), "workspace", "data");
            CHECK(keel::fs_create_dirs(ui_examples.as_ref()).is_ok());
            CHECK(keel::fs_create_dirs(ui_ws_data.as_ref()).is_ok());

            const keel::String ui_helper = keel::path_join(ui_examples.as_ref(), "vfs_helper.m");
            const keel::String ui_in_txt = keel::path_join(ui_ws_data.as_ref(), "in.txt");
            CHECK(keel::fs_write_text(ui_helper.as_ref(), "function y = vfs_helper(x)\ny = x * 3;\nend\n").is_ok());
            CHECK(keel::fs_write_text(ui_in_txt.as_ref(), "hello-vfs").is_ok());

            keel::ipc::ChannelOptions ch_opts{};
            ch_opts.magic = kIdeMagic;
            auto pair_res = keel::ipc::IpcChannel::create_pair(ch_opts);
            CHECK(pair_res.is_ok());
            if (pair_res.is_ok()) {
                EngineSession ui_sess;
                ui_sess.attachChannel(keel::move(pair_res.value().first));
                ui_sess.setIsolatedWorkerVfs(true, ui_root.as_ref());

                // Engine-free mock worker hosting a separate isolated VFS root via VfsSyncTracker
                VfsSyncTracker worker_vfs;
                worker_vfs.setSandboxRoot(wk_root.as_ref());
                worker_vfs.reset();
                const keel::String wk_helper = keel::path_join(wk_examples.as_ref(), "vfs_helper.m");
                const keel::String wk_in_txt = keel::path_join(wk_ws_data.as_ref(), "in.txt");
                const keel::String wk_out_bin = keel::path_join(wk_ws_data.as_ref(), "out.bin");
                const keel::String ui_out_bin = keel::path_join(ui_ws_data.as_ref(), "out.bin");

                keel::ipc::IpcChannel worker_ch = keel::move(pair_res.value().second);
                auto worker_thr_res = keel::Thread::spawn([&]() {
                    for (;;) {
                        auto r = worker_ch.recv();
                        if (r.is_err()) {
                            break;
                        }
                        const keel::ipc::Frame& frame = r.value();
                        const IdeMsgType mt = keel::from_underlying<IdeMsgType>(frame.msg_type);
                        if (mt == IdeMsgType::ShutdownReq) {
                            keel::discard(worker_ch.send(keel::to_underlying(IdeMsgType::PongResp), frame.request_id));
                            break;
                        }
                        if (mt == IdeMsgType::VfsSyncReq) {
                            keel::discard(worker_vfs.applySyncFrame(frame.bytes()));
                            continue;
                        }
                        if (mt == IdeMsgType::EvalReq) {
                            auto dec = decode_eval_req(frame.bytes());
                            const bool is_gen = dec.is_ok() && dec.value().code.as_ref().find("gen_bin") != keel::kInvalidIndex;
                            if (is_gen) {
                                keel::Array<keel::u8> payload;
                                payload.resize(1300001u, 0u);
                                for (keel::usize i = 0u; i < payload.size(); ++i) {
                                    payload[i] = keel::as<keel::u8>(i % 251u);
                                }
                                keel::discard(keel::fs_write_file(wk_out_bin.as_ref(), payload.as_ref()));
                            }
                            keel::Array<keel::ipc::Frame> deltas;
                            if (worker_vfs.captureDeltaFrames(IdeMsgType::VfsSyncEvt, 0u, deltas)) {
                                for (keel::usize di = 0u; di < deltas.size(); ++di) {
                                    keel::discard(worker_ch.send(deltas[di]));
                                }
                            }
                            EvalResponse er;
                            er.ok = true;
                            if (auto ef = encode_eval_resp(frame.request_id, er); ef.is_ok()) {
                                keel::discard(worker_ch.send(ef.value()));
                            }
                        }
                    }
                }, "nk_vfs_mock_worker");
                CHECK(worker_thr_res.is_ok());
                keel::Thread worker_thr = worker_thr_res.is_ok() ? keel::move(worker_thr_res.value()) : keel::Thread{};

                auto waitSess = [&](auto&& pred, keel::u64 timeout_ms) {
                    const keel::u64 start = keel::monotonic_ns();
                    for (;;) {
                        ui_sess.poll();
                        if (pred()) return true;
                        if ((keel::monotonic_ns() - start) >= timeout_ms * 1000000ULL) return false;
                        keel::sleep_us(2000ULL);
                    }
                };

                const keel::u64 prev_vfs_rev = ui_sess.vfsRevision();
                CHECK(ui_sess.eval("gen_bin", false) != 0u);
                CHECK(waitSess([&]() {
                    return !ui_sess.isBusy() && keel::fs_is_file(ui_out_bin.as_ref());
                }, 10000ULL));

                CHECK(keel::fs_is_file(wk_helper.as_ref()));
                CHECK(keel::fs_is_file(wk_in_txt.as_ref()));
                CHECK(ui_sess.vfsRevision() > prev_vfs_rev);
                CHECK(keel::fs_is_file(ui_out_bin.as_ref()));

                auto ui_bin_res = keel::fs_read_file(ui_out_bin.as_ref());
                CHECK(ui_bin_res.is_ok());
                if (ui_bin_res.is_ok()) {
                    const auto& bytes = ui_bin_res.value();
                    CHECK(bytes.size() == 1300001u);
                    bool match = (bytes.size() == 1300001u);
                    for (keel::usize i = 0u; match && i < bytes.size(); ++i) {
                        if (bytes[i] != keel::as<keel::u8>(i % 251u)) {
                            match = false;
                        }
                    }
                    CHECK(match);
                }

                // Deletion propagates UI -> Worker and produces zero echo frames afterwards
                CHECK(keel::fs_remove(ui_in_txt.as_ref()).is_ok());
                ui_sess.notifyLocalVfsMutated();
                CHECK(ui_sess.eval("chk_del", false) != 0u);
                CHECK(waitSess([&]() { return !ui_sess.isBusy() && !keel::fs_exists(wk_in_txt.as_ref()); }, 5000ULL));

                keel::Array<keel::ipc::Frame> echo_frames;
                CHECK(!worker_vfs.captureDeltaFrames(IdeMsgType::VfsSyncEvt, 0u, echo_frames));
                CHECK(echo_frames.empty());

                ui_sess.stop();
                worker_thr.join();
            }
            keel::discard(keel::fs_remove_all(ui_root.as_ref()));
            keel::discard(keel::fs_remove_all(wk_root.as_ref()));
        }
    }

    // 52. Web Virtual FS UI Mode: File -> Import... + Save Untitled via in-app FilePickerModal
    {
        auto tmp_res = keel::fs_create_temp_dir("nk_web_vfs_ui_");
        CHECK(tmp_res.is_ok());
        if (tmp_res.is_ok()) {
            const keel::String tmp_dir = keel::path_normalize(tmp_res.value().as_ref());
            IdeApp web_app;
            web_app.setVirtualFsRootBoundary(tmp_dir.as_ref());
            web_app.session().setInitialCwd(tmp_dir.as_ref());
            guikit::TestDriver w_drv({1440.0f, 860.0f});

            bool import_called = false;
            keel::u32 sync_calls = 0u;
            guikit::FilePickerModal host_picker{};
            keel::Function<void(guikit::FileDialogResult)> picker_cb{};

            guikit::WindowHostService web_host{};
            web_host.supportsFileDialogs = []() { return false; };
            web_host.supportsVirtualFileTransfer = []() { return true; };
            web_host.supportsMultiWindow = []() { return false; };
            web_host.supportsWindowClose = []() { return false; };
            web_host.syncVirtualFilesystem = [&sync_calls]() { ++sync_calls; };
            web_host.importVirtualFilesAsync = [&](
                keel::StringRef dest_dir,
                keel::ArrayRef<guikit::FileDialogFilter>,
                bool,
                keel::Function<void(guikit::FileDialogResult)> on_done
            ) {
                import_called = true;
                keel::String imported = keel::path_normalize(keel::path_join(dest_dir, "imported_web.m").as_ref());
                CHECK(keel::fs_write_text(imported.as_ref(), "w_val = 99;\n").is_ok());
                guikit::FileDialogResult res{};
                res.accepted = true;
                res.supported = true;
                res.paths.push_back(keel::move(imported));
                if (on_done) {
                    on_done(keel::move(res));
                }
            };
            web_host.showFileDialogAsync = [&](
                const guikit::FileDialogOptions& opts,
                keel::Function<void(guikit::FileDialogResult)> on_done
            ) {
                picker_cb = keel::move(on_done);
                host_picker.Open(opts);
            };
            w_drv.GetContext().SetWindowHostService(keel::move(web_host));

            auto renderWeb = [&](guikit::Context& ui) {
                web_app.render(ui, nullptr);
                if (host_picker.IsOpen()) {
                    host_picker.Render(ui, [&](guikit::FileDialogResult r) {
                        auto cb = keel::move(picker_cb);
                        picker_cb = {};
                        if (cb) {
                            cb(keel::move(r));
                        }
                    });
                }
            };
            w_drv.Mount(renderWeb, 2);
            CHECK(!web_app.companionServer().isRunning());
            CHECK(!web_app.hostCapabilities().companion_windows);
            CHECK(!web_app.hostCapabilities().window_close);
            CHECK(web_app.hostCapabilities().virtual_file_transfer);
            CHECK(!web_app.hostCapabilities().host_folder_navigation);

            // File menu shows Import... instead of Open..., and hides Open Folder / Open Recent Folder / Exit
            CHECK(w_drv.Click("File"));
            w_drv.StepFrame();
            CHECK(w_drv.Exists("Import..."));
            CHECK(!w_drv.Exists("Open..."));
            CHECK(!w_drv.Exists("Open Folder..."));
            CHECK(!w_drv.Exists("Open Recent Folder"));
            CHECK(!w_drv.Exists("Exit"));
            CHECK(w_drv.Click("Import..."));
            w_drv.StepFrame();
            w_drv.StepFrame();
            CHECK(import_called);
            CHECK(sync_calls >= 1u);

            bool found_imported_tab = false;
            for (keel::usize i = 0u; i < web_app.editorPanel().documentCount(); ++i) {
                if (web_app.editorPanel().documents()[i]->title == "imported_web.m") {
                    found_imported_tab = true;
                    break;
                }
            }
            CHECK(found_imported_tab);

            // Save Script on Untitled1.m opens FilePickerModal and persists into cwd
            const keel::u32 prev_sync = sync_calls;
            web_app.editorPanel().newUntitled("saved_web = 123;\n");
            web_app.editorPanel().saveActiveDocumentAsync(w_drv.GetContext(), tmp_dir.as_ref());
            w_drv.StepFrame();
            CHECK(host_picker.IsOpen());
            CHECK(w_drv.Click("Save"));
            w_drv.StepFrame();
            w_drv.StepFrame();
            CHECK(!host_picker.IsOpen());
            CHECK(sync_calls > prev_sync);
            const keel::String saved_target = keel::path_join(tmp_dir.as_ref(), web_app.editorPanel().activeDocument()->title.as_ref());
            CHECK(keel::fs_is_file(saved_target.as_ref()));
            CHECK(!web_app.editorPanel().activeDocument()->isDirty());

            // Layout menu hides surface mode submenus and uses non-window auto-open labels
            CHECK(w_drv.Click("Layout"));
            w_drv.StepFrame();
            CHECK(w_drv.Exists("Figures Mode"));
            CHECK(!w_drv.Exists("Workspace Mode"));
            CHECK(!w_drv.Exists("Filesystem Mode"));
            CHECK(!w_drv.Exists("Terminal Mode"));
            CHECK(w_drv.MoveTo("Figures Mode"));
            w_drv.GetContext().AdvanceTime(0.30);
            w_drv.Settle(2u);
            CHECK(w_drv.Exists("Don't Auto-Open"));
            CHECK(w_drv.Exists("Auto-Open"));
            CHECK(!w_drv.Exists("Modal Dialog"));
            CHECK(!w_drv.Exists("Separate Window"));
            CHECK(!w_drv.Exists("Open Window"));
            CHECK(!web_app.autoOpenFigures());
            CHECK(w_drv.Click("Auto-Open"));
            CHECK(web_app.autoOpenFigures());
            CHECK(w_drv.Click("Don't Auto-Open"));
            CHECK(!web_app.autoOpenFigures());
            w_drv.PressKey(guikit::Key::Escape);
            w_drv.Settle(2u);

            // Forced SeparateWindow modes still route to built-in modals with no pop-out controls
            web_app.setWorkspaceMode(IdeSurfaceMode::SeparateWindow);
            web_app.setFiguresMode(IdeSurfaceMode::SeparateWindow);
            web_app.setFilesystemMode(IdeSurfaceMode::SeparateWindow);
            web_app.setTerminalMode(IdeSurfaceMode::SeparateWindow);

            web_app.openWorkspace();
            w_drv.Settle(2u);
            CHECK(web_app.workspaceModal().isOpen());
            CHECK(!w_drv.Exists("Open Workspace in separate window"));
            web_app.workspaceModal().close();
            w_drv.Settle(2u);

            web_app.openFiguresOverview();
            w_drv.Settle(2u);
            CHECK(web_app.figuresModal().isOpen());
            CHECK(!w_drv.Exists("Open Figures in separate window"));
            web_app.figuresModal().close();
            w_drv.Settle(2u);

            web_app.openFilesystem();
            w_drv.Settle(2u);
            CHECK(web_app.filesystemModal().isOpen());
            CHECK(!w_drv.Exists("Open Filesystem in separate window"));
            web_app.filesystemModal().close();
            w_drv.Settle(2u);

            web_app.openTerminal();
            w_drv.Settle(2u);
            CHECK(web_app.terminalModal().isOpen());
            CHECK(!w_drv.Exists("Open Terminal in separate window"));
            web_app.terminalModal().close();
            w_drv.Settle(2u);

            // Live engine: auto-open routes to FiguresModal and docked context menus hide Separate Window items
            CHECK(web_app.startEngine(numkit_exe.as_ref()));
            CHECK(pumpUntil(w_drv, web_app, [&]() { return web_app.session().isConnected(); }));
            web_app.setAutoOpenFigures(true);
            keel::discard(web_app.session().eval("web_v = 42; figure(1); plot(1:4);", true));
            CHECK(pumpUntil(w_drv, web_app, [&]() {
                if (web_app.session().isBusy() || web_app.session().figures().empty()) {
                    return false;
                }
                const auto ws = web_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "web_v") {
                        return true;
                    }
                }
                return false;
            }));
            CHECK(web_app.figuresModal().isOpen());
            CHECK(!w_drv.Exists("Open Figures in separate window"));
            CHECK(!w_drv.Exists("Open Figure in separate window"));
            web_app.figuresModal().close();
            w_drv.Settle(2u);

            w_drv.RightClick("web_v");
            w_drv.Settle(2u);
            CHECK(w_drv.Exists("Inspect"));
            CHECK(!w_drv.Exists("Inspect in Separate Window"));
            w_drv.PressKey(guikit::Key::Escape);
            w_drv.Settle(2u);

            CHECK(w_drv.Exists("Figure 1"));
            w_drv.RightClick("Figure 1");
            w_drv.Settle(2u);
            CHECK(!w_drv.Exists("Open in Separate Window"));
            w_drv.PressKey(guikit::Key::Escape);
            w_drv.Settle(2u);

            const guikit::Rect fs_tree_r = web_app.filesystemPanel().tree().treeBounds();
            CHECK(fs_tree_r.w > 1.0f && fs_tree_r.h > 1.0f);
            w_drv.RightClick({fs_tree_r.Center().x, fs_tree_r.Bottom() - 12.0f});
            w_drv.Settle(2u);
            CHECK(w_drv.Exists("Import Files..."));
            w_drv.PressKey(guikit::Key::Escape);
            w_drv.Settle(2u);

            web_app.session().stop();
            keel::discard(keel::fs_remove_all(tmp_dir.as_ref()));
        }
    }

    // 52b. Orthogonal Single-Window Host on Real Filesystem (host folders enabled, no VFS, no multi-window, no Exit)
    {
        IdeApp single_app;
        guikit::TestDriver s_drv({1440.0f, 860.0f});
        guikit::WindowHostService single_host{};
        single_host.supportsFileDialogs = []() { return true; };
        single_host.supportsVirtualFileTransfer = []() { return false; };
        single_host.supportsMultiWindow = []() { return false; };
        single_host.supportsWindowClose = []() { return false; };
        s_drv.GetContext().SetWindowHostService(keel::move(single_host));
        s_drv.Mount([&](guikit::Context& ui) { single_app.render(ui, nullptr); }, 2);

        CHECK(!single_app.companionServer().isRunning());
        CHECK(single_app.hostCapabilities().native_file_dialogs);
        CHECK(!single_app.hostCapabilities().virtual_file_transfer);
        CHECK(single_app.hostCapabilities().host_folder_navigation);
        CHECK(!single_app.hostCapabilities().companion_windows);
        CHECK(!single_app.hostCapabilities().window_close);

        CHECK(s_drv.Click("File"));
        s_drv.StepFrame();
        CHECK(s_drv.Exists("Open..."));
        CHECK(s_drv.Exists("Open Folder..."));
        CHECK(s_drv.Exists("Open Recent Folder"));
        CHECK(!s_drv.Exists("Import..."));
        CHECK(!s_drv.Exists("Download Script"));
        CHECK(!s_drv.Exists("Exit"));
        s_drv.PressKey(guikit::Key::Escape);
        s_drv.Settle(2u);

        CHECK(s_drv.Click("Layout"));
        s_drv.StepFrame();
        CHECK(s_drv.Exists("Figures Mode"));
        CHECK(!s_drv.Exists("Workspace Mode"));
        CHECK(!s_drv.Exists("Filesystem Mode"));
        CHECK(!s_drv.Exists("Terminal Mode"));
        CHECK(s_drv.MoveTo("Figures Mode"));
        s_drv.GetContext().AdvanceTime(0.30);
        s_drv.Settle(2u);
        CHECK(s_drv.Exists("Don't Auto-Open"));
        CHECK(s_drv.Exists("Auto-Open"));
        CHECK(!s_drv.Exists("Separate Window"));
        s_drv.PressKey(guikit::Key::Escape);
        s_drv.Settle(2u);

        single_app.setWorkspaceMode(IdeSurfaceMode::SeparateWindow);
        single_app.openWorkspace();
        s_drv.Settle(2u);
        CHECK(single_app.workspaceModal().isOpen());
        CHECK(!s_drv.Exists("Open Workspace in separate window"));
        single_app.workspaceModal().close();
    }

    // 53. End-to-end .nk live syntax check, UI preview panel replay, interaction, StopApp & Workspace class name
    {
        auto tmp_res = keel::fs_create_temp_dir("nk_ui_e2e_");
        CHECK(tmp_res.is_ok());
        if (tmp_res.is_ok()) {
            const keel::String tmp_dir = keel::path_normalize(tmp_res.value().as_ref());
            const keel::String nk_path = keel::path_join(tmp_dir.as_ref(), "mini_app.nk");
            const keel::StringRef nk_src =
                "// Mini spectrum UI app\n"
                "pub APP_TITLE = \"Mini Spectrum\";\n"
                "ui = use(\"ui\");\n"
                "MiniApp = struct {\n"
                "    thresholdDb: f64 = -40.0;\n"
                "    paused: bool = false;\n"
                "    spectrumDb: mat<f64, 1, 8>;\n"
                "\n"
                "    view = fn(self: ref) {\n"
                "        ui.Card(.gap = 12.0, .padding = 16.0) {\n"
                "            ui.Heading(APP_TITLE);\n"
                "            ui.Slider(&self.thresholdDb, -100.0, 0.0, .format = \"{:.1f} dB\");\n"
                "            ui.CanvasWidget(.height = 180.0, .draw = fn(canvas, rect) {\n"
                "                canvas.strokePolyline(rect, self.spectrumDb, .gridDivs = 4, .minY = -120.0, .maxY = 0.0, .color = 0x38BDF8FF);\n"
                "            });\n"
                "            ui.Row(.gap = 8.0) {\n"
                "                if ui.Button(if self.paused { \"Resume\" } else { \"Pause\" }) {\n"
                "                    self.paused = !self.paused;\n"
                "                }\n"
                "            }\n"
                "        }\n"
                "    }\n"
                "}\n"
                "app = MiniApp(.spectrumDb = zeros(1, 8));\n"
                "ui.run(&app, .title = APP_TITLE, .width = 800, .height = 600);\n";
            CHECK(keel::fs_write_text(nk_path.as_ref(), nk_src).is_ok());

            IdeApp nk_app;
            CHECK(nk_app.startEngine(numkit_exe.as_ref()));
            guikit::TestDriver nk_drv({1440.0f, 860.0f});
            nk_drv.Mount([&nk_app](guikit::Context& ui) {
                nk_app.render(ui, nullptr, "TestDriver");
            }, 2u);
            CHECK(pumpUntil(nk_drv, nk_app, [&]() { return nk_app.session().isConnected(); }));

            CHECK(nk_app.openFile(nk_path.as_ref()));
            nk_drv.Settle(2u);
            ScriptDocument* nk_doc = nk_app.editorPanel().activeDocument();
            CHECK(nk_doc != nullptr);
            if (nk_doc != nullptr) {
                const keel::u64 target_rev = nk_doc->text_doc.Revision();
                nk_drv.GetContext().AdvanceTime(0.35);
                nk_drv.StepFrame();
                CHECK(pumpUntil(nk_drv, nk_app, [&]() {
                    return nk_doc->syntax_checked_revision == target_rev && !nk_doc->syntax_check_pending;
                }));
                CHECK(nk_doc->syntax_checked_revision == target_rev);
                CHECK(nk_doc->diagnostics.empty());
            }

            nk_app.editorPanel().runActiveScript(nk_app.session(), false);
            CHECK(pumpUntil(nk_drv, nk_app, [&]() {
                return nk_app.session().isNkUiActive() && nk_drv.ContainsText("Mini Spectrum") && nk_drv.ContainsText("Pause");
            }));
            CHECK(nk_app.session().isNkUiActive());
            CHECK(nk_drv.ContainsText("Mini Spectrum"));
            CHECK(nk_drv.ContainsText("Pause"));

            CHECK(nk_drv.Click("Pause"));
            CHECK(pumpUntil(nk_drv, nk_app, [&]() {
                return nk_drv.ContainsText("Resume");
            }));

            WireNkUiEvent stop_ev;
            stop_ev.kind = NkUiEventKind::StopApp;
            nk_app.session().sendNkUiEvent(stop_ev);
            CHECK(pumpUntil(nk_drv, nk_app, [&]() {
                return !nk_app.session().isNkUiActive() && !nk_app.session().isBusy();
            }));
            CHECK(nk_app.session().lastEvalResponse().ok);

            keel::discard(nk_app.session().refreshWorkspace());
            CHECK(pumpUntil(nk_drv, nk_app, [&]() {
                const auto ws = nk_app.session().workspace();
                for (keel::usize i = 0u; i < ws.size(); ++i) {
                    if (ws[i].name == "app") {
                        return true;
                    }
                }
                return false;
            }));
            bool found_mini_app_class = false;
            const auto ws = nk_app.session().workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "app") {
                    found_mini_app_class = (ws[i].class_name == "MiniApp");
                    if (!found_mini_app_class) {
                        keel::eprintln("[INFO] Scenario 53 app.class_name={}", ws[i].class_name.as_ref());
                    }
                    break;
                }
            }
            CHECK(found_mini_app_class);

            if (nk_app.editorPanel().activeIndex() >= 0) {
                nk_app.editorPanel().closeDocument(keel::as<keel::usize>(nk_app.editorPanel().activeIndex()));
            }
            nk_app.session().stop();
            keel::discard(keel::fs_remove_all(tmp_dir.as_ref()));
        }
    }

    // 54. Solver-driven Multi-Tier Toolbar AutoCompact in InspectorView (Zero Hardcoded Width Thresholds)
    {
        EngineSession compact_sess;
        CHECK(compact_sess.start(numkit_exe.as_ref()));
        InspectorView insp_view;
        guikit::TestDriver c_drv({1200.0f, 640.0f});
        c_drv.Mount([&](guikit::Context& ui) {
            insp_view.render(ui, compact_sess, {.show_title_bar = false});
        }, 2u);

        auto pumpCompact = [&](auto&& pred) -> bool {
            const keel::u64 deadline = keel::monotonic_ms() + 5000ULL;
            for (;;) {
                compact_sess.poll();
                c_drv.StepFrame();
                if (pred()) {
                    c_drv.Settle(2u);
                    return true;
                }
                if (keel::monotonic_ms() >= deadline) {
                    return false;
                }
                keel::sleep_ms(2ULL);
            }
        };

        CHECK(pumpCompact([&]() { return compact_sess.isConnected(); }));
        keel::discard(compact_sess.eval("M_comp = magic(4);", true));
        CHECK(pumpCompact([&]() {
            if (compact_sess.isBusy()) return false;
            const auto ws = compact_sess.workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "M_comp") return true;
            }
            return false;
        }));

        insp_view.openVariable("M_comp");
        CHECK(pumpCompact([&]() { return c_drv.ContainsText("NOTATION") && c_drv.Exists("CSV"); }));
        CHECK(c_drv.ContainsText("PRECISION"));
        CHECK(c_drv.ContainsText("WIDTH"));
        CHECK(c_drv.Exists("CSV"));

        // Tier 1 compaction: medium toolbar hides NOTATION / PRECISION / WIDTH captions while keeping CSV SplitButton label
        const keel::f32 tier0_span = c_drv.GetBounds("CSV").Right() + 62.0f;
        c_drv.SetViewport({tier0_span - 50.0f, 640.0f});
        c_drv.Settle(2u);
        CHECK(!c_drv.ContainsText("NOTATION"));
        CHECK(!c_drv.ContainsText("PRECISION"));
        CHECK(!c_drv.ContainsText("WIDTH"));
        CHECK(c_drv.Exists("CSV"));

        // Tier 2 compaction: narrower toolbar collapses CSV SplitButton to icon-only
        const keel::f32 tier1_span = c_drv.GetBounds("CSV").Right() + 62.0f;
        c_drv.SetViewport({tier1_span - 16.0f, 640.0f});
        c_drv.Settle(2u);
        CHECK(!c_drv.Exists("CSV"));

        compact_sess.stop();
    }

    // 55. Programmatic App Designer uifigure + uigridlayout + uibutton + uiaxes hosted inside FiguresView
    {
        EngineSession ui_sess;
        CHECK(ui_sess.start(numkit_exe.as_ref()));
        FiguresView figs_view;
        guikit::TestDriver u_drv({960.0f, 620.0f});
        u_drv.Mount([&](guikit::Context& ui) {
            figs_view.render(ui, ui_sess, {.show_title_bar = false});
        }, 2u);

        auto pumpUiFig = [&](auto&& pred) -> bool {
            const keel::u64 deadline = keel::monotonic_ms() + 6000ULL;
            for (;;) {
                ui_sess.poll();
                u_drv.StepFrame();
                if (pred()) {
                    u_drv.Settle(2u);
                    return true;
                }
                if (keel::monotonic_ms() >= deadline) {
                    return false;
                }
                keel::sleep_ms(2ULL);
            }
        };

        CHECK(pumpUiFig([&]() { return ui_sess.isConnected(); }));
        keel::discard(ui_sess.eval(
            "u_cnt = 0;\n"
            "u_fig = uifigure(Name='Live UI App', Position=[60 60 720 460]);\n"
            "u_gl = uigridlayout(u_fig, [2 2], RowHeight={36, '1x'}, ColumnWidth={180, '1x'});\n"
            "u_btn = uibutton(u_gl, Text='Trigger Pulse', "
            "    ButtonPushedFcn=@(s,e) evalin('base', 'u_cnt = u_cnt + 1; u_lbl.Text = sprintf(''Pulses: %d'', u_cnt);'));\n"
            "u_lbl = uilabel(u_gl, Text='Pulses: 0');\n"
            "u_ax = uiaxes(u_gl); u_ax.Layout.Row = 2; u_ax.Layout.Column = [1 2];\n"
            "plot(u_ax, 1:8, sin(1:8));\n",
            true
        ));
        CHECK(pumpUiFig([&]() {
            return !ui_sess.isBusy() && !ui_sess.figures().empty();
        }));

        // Overview gallery thumbnail scales the entire uifigure proportionally without cropping right-hand columns
        figs_view.openOverview();
        CHECK(pumpUiFig([&]() {
            return figs_view.isOverview() && u_drv.Exists("Trigger Pulse") && u_drv.ContainsText("Pulses: 0");
        }));

        // Opening the figure mounts the live interactive UiFigurePresenter
        figs_view.openFigure(ui_sess.figures()[0].node_id);
        CHECK(pumpUiFig([&]() {
            return !figs_view.isOverview() && u_drv.ContainsText("UI App Ready") &&
                   u_drv.Exists("Trigger Pulse") && u_drv.ContainsText("Pulses: 0");
        }));

        CHECK(u_drv.Click("Trigger Pulse"));
        CHECK(pumpUiFig([&]() {
            return u_drv.ContainsText("Pulses: 1");
        }));

        ui_sess.stop();
    }

    // 56. edit(file) OpenEditorFileEvt in IdeApp + HtmlFallbackServer 127.0.0.1:0 token-scoped HTTP bridge
    {
        if (auto tmp_res = keel::fs_create_temp_dir("nk_edit_fb_"); tmp_res.is_ok()) {
            const keel::String tmp_dir = keel::path_normalize(tmp_res.value());
            const keel::String m_path = keel::path_normalize(keel::path_join(tmp_dir.as_ref(), "edit_target_test.m"));
            CHECK(keel::fs_write_text(m_path.as_ref(), "function z = edit_target_test(a)\nz = a * 3;\nend\n").is_ok());

            IdeApp ed_app;
            guikit::TestDriver ed_drv({1280.0f, 760.0f});
            ed_drv.Mount([&](guikit::Context& ui) {
                ed_app.render(ui, nullptr);
            }, 2u);
            CHECK(ed_app.startEngine(numkit_exe.as_ref()));
            CHECK(pumpUntil(ed_drv, ed_app, [&]() { return ed_app.session().isConnected(); }));
            keel::discard(ed_app.session().setCwd(tmp_dir.as_ref()));
            CHECK(pumpUntil(ed_drv, ed_app, [&]() { return ed_app.session().cwd() == tmp_dir.as_ref(); }));

            keel::discard(ed_app.session().eval("edit('edit_target_test.m');", true));
            CHECK(pumpUntil(ed_drv, ed_app, [&]() {
                const ScriptDocument* doc = ed_app.editorPanel().activeDocument();
                return doc != nullptr && doc->title.as_ref() == "edit_target_test.m";
            }));
            ed_app.session().stop();

            // Verify HtmlFallbackServer serves injected bridge HTML, rejects wrong tokens (403), and bridges /api/out + /api/in
            const keel::String html_path = keel::path_normalize(keel::path_join(tmp_dir.as_ref(), "fb_panel.html"));
            CHECK(keel::fs_write_text(
                html_path.as_ref(),
                "<!doctype html><html><head><title>FB</title></head><body><h1>FallbackUI</h1></body></html>"
            ).is_ok());

            FigureViewResponse wire{};
            wire.ok = true;
            wire.fig_node_id = 11;
            wire.is_ui_figure = true;
            wire.fig_width = 640.0;
            wire.fig_height = 480.0;
            WireUiNodeData wn{};
            wn.node_id = 22;
            wn.parent_id = 11;
            wn.kind = 25u;
            wn.visible = true;
            wn.enabled = true;
            wn.html_source = html_path.clone();
            wn.html_data_json = keel::String::from("{\"level\":5}");
            wn.html_events.push_back(WireUiHtmlEvent{1u, keel::String::from("State"), keel::String::from("{\"ok\":true}")});
            wire.ui_nodes.push_back(keel::move(wn));

            keel::Arena fb_arena(64u * 1024u);
            guikit::plot::FigureSceneView scene = EngineFigureHost::projectWireFigure(wire, fb_arena);
            HtmlFallbackServer fb_srv;
            fb_srv.syncSceneAndInjectUrls(wire, scene, fb_arena);
            CHECK(scene.uiNodes.size() == 1u);
            const keel::StringRef page_url = scene.uiNodes[0u].url;
            CHECK(page_url.starts_with("http://127.0.0.1:"));

            keel::http::HttpClient http_cli;
            const auto page_res = http_cli.execute(keel::http::HttpRequestView{.url = page_url});
            CHECK(page_res.is_ok());
            if (page_res.is_ok()) {
                CHECK(page_res.value().status_code == 200);
                CHECK(page_res.value().body_as_text().contains("__guikitHtmlComponent"));
                CHECK(page_res.value().body_as_text().contains("FallbackUI"));
            }

            const auto parsed = keel::http::parse_url(page_url);
            CHECK(parsed.is_ok());
            if (parsed.is_ok()) {
                const keel::String bad_url = keel::format("http://127.0.0.1:{}/badtoken/api/out", parsed.value().port);
                const auto bad_res = http_cli.execute(keel::http::HttpRequestView{.url = bad_url.as_ref()});
                CHECK(bad_res.is_ok() && bad_res.value().status_code == 403);

                // Extract token from `/<token>/s/<sid>/...`
                const keel::StringRef pq = parsed.value().path_and_query.as_ref();
                const keel::usize second_slash = (pq.size() > 1u) ? pq.substr(1u).find('/') : keel::kInvalidIndex;
                CHECK(second_slash != keel::kInvalidIndex);
                if (second_slash != keel::kInvalidIndex) {
                    const keel::StringRef tok = pq.substr(1u, second_slash);
                    const keel::u64 sid = (keel::as<keel::u64>(11u) << 32u) | 22u;
                    const keel::String out_url = keel::format(
                        "http://127.0.0.1:{}/{}/api/out?sid={}&after=0",
                        parsed.value().port, tok, sid
                    );
                    const auto out_res = http_cli.execute(keel::http::HttpRequestView{.url = out_url.as_ref()});
                    CHECK(out_res.is_ok() && out_res.value().status_code == 200);
                    if (out_res.is_ok()) {
                        CHECK(out_res.value().body_as_text().contains("\"hasData\":true"));
                        CHECK(out_res.value().body_as_text().contains("\"State\""));
                    }

                    const keel::String in_url = keel::format(
                        "http://127.0.0.1:{}/{}/api/in?sid={}",
                        parsed.value().port, tok, sid
                    );
                    constexpr keel::StringRef kPostBody = "{\"kind\":\"event\",\"name\":\"FromBrowser\",\"data\":{\"k\":99}}";
                    const keel::http::HttpHeaderRef hdrs[1] = {{"Content-Type", "application/json"}};
                    const auto in_res = http_cli.execute(keel::http::HttpRequestView{
                        .url = in_url.as_ref(),
                        .method = keel::http::HttpMethod::Post,
                        .headers = keel::ArrayRef<keel::http::HttpHeaderRef>(hdrs, 1u),
                        .body = keel::ByteRef(reinterpret_cast<const keel::u8*>(kPostBody.data()), kPostBody.size())
                    });
                    CHECK(in_res.is_ok() && in_res.value().status_code == 200);

                    keel::Array<guikit::plot::UiEventPayload> fb_evs;
                    fb_srv.drainIncomingEvents(fb_evs);
                    CHECK(fb_evs.size() == 1u);
                    if (!fb_evs.empty()) {
                        CHECK(fb_evs[0u].kind == guikit::plot::UiEventKind::HtmlEvent);
                        CHECK(fb_evs[0u].figNodeId == 11);
                        CHECK(fb_evs[0u].nodeId == 22);
                        CHECK(fb_evs[0u].textVal.as_ref() == "FromBrowser");
                        CHECK(fb_evs[0u].jsonVal.as_ref().contains("99"));
                    }
                }
            }

            // Regression check: background thumbnail PaintOffscreen must NEVER resize an active interactive uihtml surface,
            // and pointer dragging inside uihtml must NEVER emit FigureMouseDown/FigureMouseMove!
            {
                struct MockHtmlProvider final : public guikit::IHtmlSurfaceProvider {
                    keel::u32 lastW = 0u;
                    keel::u32 lastH = 0u;
                    keel::f32 lastScale = 0.0f;
                    keel::u32 syncCalls = 0u;
                    keel::u32 pointerDownCalls = 0u;
                    keel::u32 pointerMoveCalls = 0u;
                    keel::u32 dummyPixel = 0xFF336699u;
                    [[nodiscard]] bool IsAvailable() const noexcept override { return true; }
                    void SyncSurface(keel::u64, keel::StringRef, keel::u32 w, keel::u32 h, keel::f32 s) override {
                        lastW = w;
                        lastH = h;
                        lastScale = s;
                        ++syncCalls;
                    }
                    void SetDataJson(keel::u64, keel::StringRef) override {}
                    void PostEventToHtml(keel::u64, keel::u64, keel::StringRef, keel::StringRef) override {}
                    void SendPointer(keel::u64, guikit::HtmlPointerAction a, guikit::Vec2, guikit::MouseButton) override {
                        if (a == guikit::HtmlPointerAction::Down) ++pointerDownCalls;
                        else if (a == guikit::HtmlPointerAction::Move) ++pointerMoveCalls;
                    }
                    void SendWheel(keel::u64, guikit::Vec2, guikit::Vec2) override {}
                    void SendKey(keel::u64, guikit::Key, guikit::KeyModifiers, bool) override {}
                    void SendText(keel::u64, keel::StringRef) override {}
                    void DrainIncomingEvents(keel::u64, keel::Array<guikit::HtmlIncomingEvent>& out) override { out.clear(); }
                    [[nodiscard]] bool ReadPixelsAbgr(keel::u64, guikit::PixelRef& outPx, keel::u64& outGen) const noexcept override {
                        outPx = guikit::PixelRef(keel::ArrayRef<keel::u32>(&dummyPixel, 1u), 1u, 1u);
                        outGen = 3u;
                        return true;
                    }
                    void ReleaseSurface(keel::u64) noexcept override {}
                } mockHtml;

                struct CountingUiHost final : public guikit::plot::IFigureHost {
                    keel::u32 figMouseEvents = 0u;
                    [[nodiscard]] bool IsConnected() const noexcept override { return true; }
                    [[nodiscard]] bool IsFigureListReady() const noexcept override { return true; }
                    [[nodiscard]] keel::u64 SceneGeneration() const noexcept override { return 1u; }
                    [[nodiscard]] keel::usize FigureCount() const noexcept override { return 1u; }
                    [[nodiscard]] guikit::plot::FigureSummary FigureSummaryAt(keel::usize) const override { return {}; }
                    [[nodiscard]] keel::i32 ActiveFigureId() const noexcept override { return 11; }
                    bool TryGetFigureScene(keel::i32, keel::u64, keel::Arena&, guikit::plot::FigureSceneView&) override { return false; }
                    bool TryGetCachedPreviewScene(keel::i32, keel::Arena&, guikit::plot::FigureSceneView&) override { return false; }
                    void DispatchUiEvent(const guikit::plot::UiEventPayload& ev) override {
                        if (ev.kind == guikit::plot::UiEventKind::FigureMouseDown ||
                            ev.kind == guikit::plot::UiEventKind::FigureMouseMove ||
                            ev.kind == guikit::plot::UiEventKind::FigureMouseUp) {
                            ++figMouseEvents;
                        }
                    }
                } countingHost;

                guikit::IHtmlSurfaceProvider* prevProv = guikit::GetDefaultHtmlSurfaceProvider();
                guikit::SetDefaultHtmlSurfaceProvider(&mockHtml);

                wire.has_window_mouse_callbacks = true;
                wire.fig_width = 1600.0;
                wire.fig_height = 820.0;
                wire.ui_nodes[0u].pos_left = 0.0f;
                wire.ui_nodes[0u].pos_bottom = 0.0f;
                wire.ui_nodes[0u].pos_width = 330.0f;
                wire.ui_nodes[0u].pos_height = 820.0f;
                keel::Arena p_arena(64u * 1024u);
                const guikit::plot::FigureSceneView p_scene = EngineFigureHost::projectWireFigure(wire, p_arena);

                guikit::plot::UiFigurePresenter livePres;
                guikit::TestDriver htmlDrv({1000.0f, 700.0f}, 1.25f);
                htmlDrv.Mount([&](guikit::Context& ui) {
                    guikit::plot::UiFigurePresenterOptions popts;
                    popts.host = countingHost;
                    livePres.Render(ui, p_scene, popts);
                }, 2u);

                const keel::u32 liveW = mockHtml.lastW;
                const keel::u32 liveH = mockHtml.lastH;
                const keel::f32 liveScale = mockHtml.lastScale;
                const keel::u32 syncAfterLive = mockHtml.syncCalls;
                CHECK(liveW > 350u && keel::abs(liveScale - 1.25f) < 0.01f);

                // Background gallery preview PaintOffscreen(allowUpscale=false) must NOT call SyncSurface!
                guikit::NullCanvas thumbCanvas;
                guikit::plot::UiFigurePresenter::PaintOffscreen(
                    thumbCanvas,
                    guikit::Rect(0.0f, 0.0f, 320.0f, 180.0f),
                    p_scene,
                    false
                );
                CHECK(mockHtml.syncCalls == syncAfterLive);
                CHECK(mockHtml.lastW == liveW && mockHtml.lastH == liveH);
                CHECK(keel::abs(mockHtml.lastScale - liveScale) < 0.01f);

                // Dragging inside the uihtml region forwards Down + Move to WebView and dispatches 0 FigureMouse* events!
                htmlDrv.Drag({120.0f, 200.0f}, {220.0f, 200.0f}, 4u);
                CHECK(mockHtml.pointerDownCalls >= 1u);
                CHECK(mockHtml.pointerMoveCalls >= 2u);
                CHECK(countingHost.figMouseEvents == 0u);

                guikit::SetDefaultHtmlSurfaceProvider(prevProv);
            }
            keel::discard(keel::fs_remove_all(tmp_dir.as_ref()));
        }
    }

    // ── Test 57: Direct engine-free guikit::inspector integration (Image / DICOM / CSV / offline MAT) ──
    {
        CHECK(InspectorView::canInspectLocalFile("scan.png"));
        CHECK(InspectorView::canInspectLocalFile("ct_slice.dcm"));
        CHECK(InspectorView::canInspectLocalFile("sheet.xlsx"));
        CHECK(InspectorView::canInspectLocalFile("table.csv"));
        CHECK(InspectorView::isBinaryLocalInspectableFile("scan.png"));
        CHECK(InspectorView::isBinaryLocalInspectableFile("ct_slice.dcm"));
        CHECK(InspectorView::isBinaryLocalInspectableFile("sheet.xlsx"));
        CHECK(!InspectorView::isBinaryLocalInspectableFile("table.csv"));
        CHECK(!InspectorView::canInspectLocalFile("script.m"));

        const keel::String tmp_dir = keel::path_join(
            keel::fs_temp_dir().value_or(keel::String::from(".")).as_ref(),
            keel::format("nk_ide_gk_insp_{}", keel::monotonic_ms()).as_ref()
        );
        keel::discard(keel::fs_create_dirs(tmp_dir.as_ref()));

        // Synthesize a valid 4x4 24-bit uncompressed BMP image on disk
        const keel::String bmp_path = keel::path_join(tmp_dir.as_ref(), "probe_img.bmp");
        {
            keel::Array<keel::u8> bmp{};
            bmp.resize(54u + 4u * 12u, 0u);
            bmp[0u] = 'B';
            bmp[1u] = 'M';
            const keel::u32 fsz = 54u + 48u;
            bmp[2u] = keel::as<keel::u8>(fsz & 0xFFu);
            bmp[10u] = 54u; // pixel data offset
            bmp[14u] = 40u; // BITMAPINFOHEADER size
            bmp[18u] = 4u;  // width = 4
            bmp[22u] = 4u;  // height = 4
            bmp[26u] = 1u;  // planes = 1
            bmp[28u] = 24u; // bpp = 24
            for (keel::usize p = 54u; p < bmp.size(); p += 3u) {
                bmp[p] = 40u;
                bmp[p + 1u] = 140u;
                bmp[p + 2u] = 220u;
            }
            CHECK(keel::fs_write_file(bmp_path.as_ref(), bmp.as_ref()).is_ok());
        }

        const keel::String csv_path = keel::path_join(tmp_dir.as_ref(), "sensors.csv");
        CHECK(keel::fs_write_text(
            csv_path.as_ref(),
            "t,ch1,ch2\n0.0,1.25,-0.5\n0.1,2.50,0.75\n"
        ).is_ok());

        IdeApp l_app;
        l_app.setWorkspaceMode(IdeSurfaceMode::ModalDialog);
        CHECK(!l_app.session().isConnected());

        guikit::TestDriver l_drv({1280.0f, 800.0f});
        l_drv.Mount([&](guikit::Context& ui) {
            l_app.render(ui, nullptr, "Headless Local Inspector");
        }, 2u);

        // `openFile` on binary image routes straight to `InspectorModal` (not `ScriptEditorPanel`) without an engine!
        CHECK(l_app.openFile(bmp_path.as_ref()));
        CHECK(l_app.inspectorModal().isOpen());
        CHECK(pumpUntil(l_drv, l_app, [&]() {
            const auto& snap = l_app.inspectorModal().view().localFileInspector().Snapshot();
            return snap.ok &&
                   snap.kind == guikit::inspector::InspectNodeKind::Image &&
                   l_drv.Exists("Inspector \xE2\x80\x94 probe_img.bmp");
        }, 5000ULL));

        // `openDataFile` on `.csv` inspects tabular rows/columns directly via `guikit::inspector::TensorInspectorView`
        l_app.openDataFile(csv_path.as_ref());
        CHECK(pumpUntil(l_drv, l_app, [&]() {
            const auto& snap = l_app.inspectorModal().view().localFileInspector().Snapshot();
            return snap.ok &&
                   (snap.kind == guikit::inspector::InspectNodeKind::Table ||
                    snap.kind == guikit::inspector::InspectNodeKind::Tensor) &&
                   l_drv.Exists("Inspector \xE2\x80\x94 sensors.csv");
        }, 5000ULL));

        // Connect live engine -> `"Load to Workspace"` host action imports `sensors.csv` as `sensors` table,
        // and `EngineInspectSource` exposes live Workspace variables directly to `guikit::inspector::InspectorView`!
        CHECK(l_app.startEngine(numkit_exe.as_ref()));
        CHECK(pumpUntil(l_drv, l_app, [&]() {
            return l_app.session().isConnected() && l_drv.Exists("Load to Workspace");
        }, 8000ULL));
        CHECK(l_drv.Click("Load to Workspace"));
        CHECK(pumpUntil(l_drv, l_app, [&]() {
            const auto ws = l_app.session().workspace();
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                if (ws[i].name == "sensors") return true;
            }
            return false;
        }, 8000ULL));

        keel::discard(l_app.session().eval("GkMat = [10 20; 30 40]; GkStruct = struct('alpha', [1 2 3]);", true));
        CHECK(pumpUntil(l_drv, l_app, [&]() { return !l_app.session().isBusy(); }, 8000ULL));

        {
            EngineInspectSource eng_src(l_app.session());
            guikit::inspector::DataInspector gk_eng_view{};
            gk_eng_view.OpenTarget("GkMat");

            guikit::TestDriver gk_drv({960.0f, 640.0f});
            gk_drv.Mount([&](guikit::Context& ui) {
                if (eng_src.Pump()) {
                    ui.RequestRepaint(1);
                }
                gk_eng_view.Render(ui, eng_src);
            }, 2u);

            CHECK(pumpUntil(gk_drv, l_app, [&]() {
                return gk_eng_view.Snapshot().ok &&
                       gk_eng_view.Snapshot().kind == guikit::inspector::InspectNodeKind::Tensor &&
                       gk_drv.ContainsText("40");
            }, 8000ULL));

            keel::String mut_err{};
            guikit::inspector::InspectSliceSpec def_slice{};
            CHECK(eng_src.CommitTensorCell("GkMat", {}, def_slice, 1u, 1u, "99", mut_err));
            CHECK(pumpUntil(gk_drv, l_app, [&]() {
                return gk_drv.ContainsText("99");
            }, 8000ULL));

            gk_eng_view.OpenTarget("GkStruct");
            CHECK(pumpUntil(gk_drv, l_app, [&]() {
                return gk_eng_view.Snapshot().ok &&
                       gk_eng_view.Snapshot().kind == guikit::inspector::InspectNodeKind::Container &&
                       gk_drv.ContainsText("alpha");
            }, 8000ULL));
        }

        l_app.inspectorModal().close();
        l_app.session().stop();
        keel::discard(keel::fs_remove_all(tmp_dir.as_ref()));
    }

    // 58. Web VFS `/home/user` Architecture: Root Boundary Confinement, Hidden `.config`/`.numkit`, & Lazy VFS Sync
    {
        auto outer_res = keel::fs_create_temp_dir("nk_web_home_root_");
        CHECK(outer_res.is_ok());
        if (outer_res.is_ok()) {
            const keel::String outer_dir = keel::path_normalize(outer_res.value().as_ref());
            const keel::String home_user = keel::path_normalize(keel::path_join(outer_dir.as_ref(), "home", "user").as_ref());
            const keel::String projects_dir = keel::path_normalize(keel::path_join(home_user.as_ref(), "projects").as_ref());
            const keel::String cfg_dir = keel::path_normalize(keel::path_join(home_user.as_ref(), ".config", "numkit").as_ref());
            const keel::String mods_root = keel::path_normalize(keel::path_join(home_user.as_ref(), ".numkit", "modules").as_ref());
            const keel::String pkg_mod_dir = keel::path_normalize(keel::path_join(mods_root.as_ref(), "demo_pkg").as_ref());
            const keel::String welcome_m = keel::path_normalize(keel::path_join(projects_dir.as_ref(), "welcome.m").as_ref());
            const keel::String sess_json = keel::path_normalize(keel::path_join(cfg_dir.as_ref(), "ide_session.json").as_ref());
            const keel::String pkg_file = keel::path_normalize(keel::path_join(pkg_mod_dir.as_ref(), "manifest.json").as_ref());
            const keel::String pkg_script = keel::path_normalize(keel::path_join(pkg_mod_dir.as_ref(), "demo_pkg_fn.m").as_ref());

            CHECK(keel::fs_create_dirs(projects_dir.as_ref()).is_ok());
            CHECK(keel::fs_create_dirs(cfg_dir.as_ref()).is_ok());
            CHECK(keel::fs_create_dirs(pkg_mod_dir.as_ref()).is_ok());
            CHECK(keel::fs_write_text(welcome_m.as_ref(), "x = 1;\n").is_ok());
            CHECK(keel::fs_write_text(sess_json.as_ref(), "{}\n").is_ok());
            CHECK(keel::fs_write_text(
                pkg_file.as_ref(),
                "{\"name\":\"demo_pkg\",\"version\":\"1.2.0\",\"description\":\"Demo installed toolbox\"}\n"
            ).is_ok());
            CHECK(keel::fs_write_text(pkg_script.as_ref(), "function y = demo_pkg_fn(x)\ny = x + 1;\nend\n").is_ok());

            // 58a. VfsSyncTracker excludes `.config` always and scans `.numkit` lazily only when `include_packages == true`
            auto wk_res = keel::fs_create_temp_dir("nk_web_home_worker_");
            CHECK(wk_res.is_ok());
            if (wk_res.is_ok()) {
                const keel::String wk_dir = keel::path_normalize(wk_res.value().as_ref());
                VfsSyncTracker ui_tracker;
                VfsSyncTracker wk_tracker;
                ui_tracker.setSandboxRoot(home_user.as_ref());
                wk_tracker.setSandboxRoot(wk_dir.as_ref());

                // Fast pass (`include_packages == false`): syncs `projects/welcome.m`, skips `.config` and `.numkit`
                keel::Array<keel::ipc::Frame> fast_frames;
                CHECK(ui_tracker.captureDeltaFrames(IdeMsgType::VfsSyncReq, 1u, fast_frames, /*include_packages=*/false));
                for (keel::usize fi = 0u; fi < fast_frames.size(); ++fi) {
                    keel::discard(wk_tracker.applySyncFrame(fast_frames[fi].bytes()));
                }
                CHECK(keel::fs_is_file(keel::path_join(wk_dir.as_ref(), "projects", "welcome.m").as_ref()));
                CHECK(!keel::fs_exists(keel::path_join(wk_dir.as_ref(), ".config").as_ref()));
                CHECK(!keel::fs_exists(keel::path_join(wk_dir.as_ref(), ".numkit").as_ref()));

                // Package pass (`include_packages == true`): syncs `.numkit/modules/demo_pkg/manifest.json`, still excludes `.config`
                keel::Array<keel::ipc::Frame> pkg_frames;
                CHECK(ui_tracker.captureDeltaFrames(IdeMsgType::VfsSyncReq, 2u, pkg_frames, /*include_packages=*/true));
                for (keel::usize fi = 0u; fi < pkg_frames.size(); ++fi) {
                    keel::discard(wk_tracker.applySyncFrame(pkg_frames[fi].bytes()));
                }
                CHECK(keel::fs_is_file(keel::path_join(wk_dir.as_ref(), ".numkit/modules", "demo_pkg", "manifest.json").as_ref()));
                CHECK(!keel::fs_exists(keel::path_join(wk_dir.as_ref(), ".config").as_ref()));

                // Subsequent fast pass (`include_packages == false`): preserves `.numkit` without emitting spurious removals
                keel::Array<keel::ipc::Frame> followup_fast;
                CHECK(!ui_tracker.captureDeltaFrames(IdeMsgType::VfsSyncReq, 3u, followup_fast, /*include_packages=*/false));
                CHECK(followup_fast.empty());
                CHECK(keel::fs_is_file(keel::path_join(wk_dir.as_ref(), ".numkit/modules", "demo_pkg", "manifest.json").as_ref()));

                keel::discard(keel::fs_remove_all(wk_dir.as_ref()));
            }

            // 58b. IdeApp Web VFS mode confines navigation to `home_user`, clamps out-of-boundary cwd to `home_user/projects`,
            //      and hides `.config` & `.numkit` by default when navigating up to `home_user`
            {
                IdeApp web_home_app;
                web_home_app.setVirtualFsRootBoundary(home_user.as_ref());
                // Intentionally set initial cwd outside boundary (`outer_dir`): must clamp to `home_user/projects`!
                web_home_app.session().setInitialCwd(outer_dir.as_ref());

                guikit::TestDriver h_drv({1440.0f, 860.0f});
                guikit::WindowHostService web_host{};
                web_host.supportsFileDialogs = []() { return false; };
                web_host.supportsVirtualFileTransfer = []() { return true; };
                web_host.supportsMultiWindow = []() { return false; };
                web_host.supportsWindowClose = []() { return false; };
                h_drv.GetContext().SetWindowHostService(keel::move(web_host));

                h_drv.Mount([&](guikit::Context& ui) {
                    web_home_app.render(ui, nullptr);
                }, 3u);

                CHECK(keel::ascii_equals_ignore_case(web_home_app.session().cwd(), projects_dir.as_ref()));
                CHECK(keel::ascii_equals_ignore_case(web_home_app.filesystemPanel().displayedPath(), projects_dir.as_ref()));
                CHECK(h_drv.Exists(".."));
                CHECK(h_drv.Exists("welcome.m"));

                // Navigate up to `home_user`: ".." disappears at rootBoundary, and `.config` / `.numkit` are hidden by default
                web_home_app.toolbar().workingDirBar().selectDirectory(
                    h_drv.GetContext(),
                    web_home_app.session(),
                    home_user.as_ref(),
                    [&](keel::StringRef) {}
                );
                h_drv.Settle(3u);
                CHECK(keel::ascii_equals_ignore_case(web_home_app.session().cwd(), home_user.as_ref()));
                CHECK(!h_drv.Exists(".."));
                CHECK(h_drv.Exists("projects"));
                CHECK(!h_drv.Exists(".config"));
                CHECK(!h_drv.Exists(".numkit"));

                // Attempting to escape above `home_user` to `outer_dir` is blocked
                guikit::ClearToasts(h_drv.GetContext());
                web_home_app.toolbar().workingDirBar().selectDirectory(
                    h_drv.GetContext(),
                    web_home_app.session(),
                    outer_dir.as_ref(),
                    [&](keel::StringRef) {}
                );
                h_drv.Settle(2u);
                CHECK(h_drv.Exists("Cannot Open Folder"));
                CHECK(keel::ascii_equals_ignore_case(web_home_app.session().cwd(), home_user.as_ref()));

                // Subsequent upward escape (e.g. `cd ..` from `/home/user` -> `/home`) clamps at `home_user`, NOT `projects`
                web_home_app.session().setInitialCwd(outer_dir.as_ref());
                h_drv.Settle(2u);
                CHECK(keel::ascii_equals_ignore_case(web_home_app.session().cwd(), home_user.as_ref()));

                // Toggling `showHiddenFiles` on docked `FilesystemPanel` syncs to `FilesystemModal`, `Context`, and `captureSessionState`
                web_home_app.filesystemPanel().setShowHiddenFiles(true);
                web_home_app.filesystemPanel().refresh();
                h_drv.Settle(2u);
                CHECK(web_home_app.filesystemModal().tree().showHiddenFiles());
                CHECK(h_drv.GetContext().GetVirtualFsShowHiddenFiles());
                CHECK(keel::ascii_equals_ignore_case(h_drv.GetContext().GetVirtualFsRootBoundary(), home_user.as_ref()));
                CHECK(h_drv.Exists(".config"));
                CHECK(h_drv.Exists(".numkit"));
                const IdeSessionState captured_hidden = web_home_app.captureSessionState(nullptr);
                CHECK(captured_hidden.filesystem_settings.show_hidden_files);

                // Full legacy `/workspace/...` session migration (`working_directory`, `open_files`, `active_file`, `search_paths`, `breakpoints`)
                IdeSessionState legacy_ws{};
                legacy_ws.filesystem_settings.show_hidden_files = false;
                legacy_ws.working_directory = keel::String::from("/workspace");
                legacy_ws.search_paths.push_back(keel::String::from("/workspace"));
                legacy_ws.recent_working_dirs.push_back(keel::String::from("/workspace"));
                IdeSavedOpenFile leg_of{};
                leg_of.path = keel::String::from("/workspace/welcome.m");
                leg_of.dock_id = keel::String::from("doc_1");
                leg_of.breakpoints.push_back(1u);
                legacy_ws.open_files.push_back(keel::move(leg_of));
                legacy_ws.active_file = keel::String::from("/workspace/welcome.m");
                IdeSavedBreakpointFile leg_bp{};
                leg_bp.path = keel::String::from("/workspace/welcome.m");
                leg_bp.lines.push_back(1u);
                legacy_ws.breakpoints.push_back(keel::move(leg_bp));

                IdeApp migrated_app;
                migrated_app.setVirtualFsRootBoundary(home_user.as_ref());
                migrated_app.applySessionState(legacy_ws);
                CHECK(!migrated_app.filesystemPanel().showHiddenFiles());
                CHECK(!migrated_app.filesystemModal().tree().showHiddenFiles());
                CHECK(keel::ascii_equals_ignore_case(migrated_app.session().cwd(), projects_dir.as_ref()));
                CHECK(migrated_app.session().configuredSearchPaths().size() == 1u &&
                      keel::ascii_equals_ignore_case(migrated_app.session().configuredSearchPaths()[0u].as_ref(), projects_dir.as_ref()));
                CHECK(migrated_app.editorPanel().activeDocument() != nullptr &&
                      keel::fs_same_file(migrated_app.editorPanel().activeDocument()->file_path.as_ref(), welcome_m.as_ref()));
            }

            // 58c. PackageManagerModal `modules_dir` wire round-trip + 1-click `Browse` into `.numkit/modules/demo_pkg`
            //      (even with `showHiddenFiles == false`) + WorkingDirBar Back button returning to `projects`
            {
                PackagesCatalogResponse cat_wire{};
                cat_wire.ok = true;
                cat_wire.host_platform = keel::String::from("wasm");
                cat_wire.modules_dir = mods_root.clone();
                WirePackageItem wp{};
                wp.name = keel::String::from("demo_pkg");
                wp.version = keel::String::from("1.2.0");
                wp.installed_version = keel::String::from("1.2.0");
                wp.is_installed = true;
                cat_wire.packages.push_back(keel::move(wp));
                auto enc_cat = encode_packages_catalog_resp(42u, cat_wire);
                CHECK(enc_cat.is_ok());
                if (enc_cat.is_ok()) {
                    auto dec_cat = decode_packages_catalog_resp(enc_cat.value().bytes());
                    CHECK(dec_cat.is_ok());
                    if (dec_cat.is_ok()) {
                        CHECK(dec_cat.value().modules_dir == mods_root);
                        CHECK(dec_cat.value().packages.size() == 1u);
                    }
                }

                const auto prev_mods_env = keel::env_get("NUMKIT_MODULES_PATH");
                keel::discard(keel::env_set("NUMKIT_MODULES_PATH", mods_root.as_ref()));

                IdeApp pkg_nav_app;
                pkg_nav_app.setVirtualFsRootBoundary(home_user.as_ref());
                pkg_nav_app.session().setInitialCwd(projects_dir.as_ref());

                guikit::TestDriver p_drv({1440.0f, 860.0f});
                p_drv.Mount([&](guikit::Context& ui) {
                    pkg_nav_app.render(ui, nullptr);
                }, 2u);

                CHECK(!pkg_nav_app.filesystemPanel().showHiddenFiles());
                CHECK(pkg_nav_app.startEngine(numkit_exe.as_ref()));
                CHECK(pumpUntil(p_drv, pkg_nav_app, [&]() {
                    return pkg_nav_app.session().isConnected() &&
                           keel::fs_same_file(pkg_nav_app.session().cwd(), projects_dir.as_ref());
                }, 8000ULL));

                pkg_nav_app.packageManagerModal().open(pkg_nav_app.session());
                CHECK(pumpUntil(p_drv, pkg_nav_app, [&]() {
                    return pkg_nav_app.packageManagerModal().isOpen() &&
                           !pkg_nav_app.packageManagerModal().resolvedModulesDir().empty() &&
                           p_drv.Exists("Installed");
                }, 8000ULL));
                CHECK(p_drv.Click("Installed"));
                CHECK(pumpUntil(p_drv, pkg_nav_app, [&]() {
                    return p_drv.Exists("demo_pkg") &&
                           p_drv.Exists("Browse");
                }, 8000ULL));
                CHECK(keel::fs_same_file(pkg_nav_app.packageManagerModal().resolvedModulesDir().as_ref(), mods_root.as_ref()));
                CHECK(keel::fs_same_file(
                    pkg_nav_app.packageManagerModal().resolvedPackageDir("demo_pkg").as_ref(),
                    pkg_mod_dir.as_ref()
                ));
                CHECK(EngineSession::isPackageTreePath("/home/user/.numkit/modules/demo_pkg/demo_pkg_fn.m"));
                CHECK(EngineSession::isPackageTreePath(pkg_mod_dir.as_ref()));
                CHECK(!EngineSession::isPackageTreePath("/home/user/projects/my.numkit.m"));

                // Maximize a non-filesystem dock pane before clicking `Browse`: `Browse` must restore expanded layout
                // so the docked `Filesystem` panel is immediately visible!
                CHECK(pkg_nav_app.dockLayout().ExpandPanel("terminal"));
                CHECK(pkg_nav_app.dockLayout().HasExpandedPanel());

                // Click `Browse` on `demo_pkg` -> closes modal, restores expanded dock, switches Filesystem directly
                // into `.numkit/modules/demo_pkg` while keeping `showHiddenFiles() == false`, and enables `[← Back]`!
                CHECK(p_drv.Click("Browse"));
                CHECK(pumpUntil(p_drv, pkg_nav_app, [&]() {
                    return !pkg_nav_app.packageManagerModal().isOpen() &&
                           !pkg_nav_app.dockLayout().HasExpandedPanel() &&
                           keel::fs_same_file(pkg_nav_app.session().cwd(), pkg_mod_dir.as_ref()) &&
                           p_drv.Exists("demo_pkg_fn.m") &&
                           p_drv.Exists("manifest.json");
                }, 8000ULL));
                CHECK(!pkg_nav_app.filesystemPanel().showHiddenFiles());
                CHECK(pkg_nav_app.toolbar().workingDirBar().canGoBack());

                // Click Back button in WorkingDirBar -> returns cleanly to `projects_dir`!
                const guikit::Rect back_r = p_drv.GetBounds(pkg_nav_app.toolbar().workingDirBar().backButtonId());
                CHECK(back_r.w > 1.0f);
                p_drv.Click(back_r.Center());
                CHECK(pumpUntil(p_drv, pkg_nav_app, [&]() {
                    return keel::fs_same_file(pkg_nav_app.session().cwd(), projects_dir.as_ref()) &&
                           p_drv.Exists("welcome.m");
                }, 8000ULL));

                // Click Forward button -> returns into `.numkit/modules/demo_pkg`, then reopen Package Manager
                // and click `Remove` while `cwd` & `FsWatcher` are actively inside `demo_pkg`:
                // `cwd` + `FsWatcher` evacuate cleanly to `projects_dir` and `demo_pkg` is removed on disk!
                const guikit::Rect fwd_r = p_drv.GetBounds(pkg_nav_app.toolbar().workingDirBar().forwardButtonId());
                CHECK(fwd_r.w > 1.0f);
                p_drv.Click(fwd_r.Center());
                CHECK(pumpUntil(p_drv, pkg_nav_app, [&]() {
                    return keel::fs_same_file(pkg_nav_app.session().cwd(), pkg_mod_dir.as_ref());
                }, 8000ULL));

                pkg_nav_app.packageManagerModal().open(pkg_nav_app.session());
                CHECK(pumpUntil(p_drv, pkg_nav_app, [&]() {
                    return pkg_nav_app.packageManagerModal().isOpen() &&
                           p_drv.Exists("demo_pkg") &&
                           p_drv.Exists("Remove");
                }, 8000ULL));
                CHECK(p_drv.Click("Remove"));
                CHECK(pumpUntil(p_drv, pkg_nav_app, [&]() {
                    return !keel::fs_exists(pkg_mod_dir.as_ref()) &&
                           keel::fs_same_file(pkg_nav_app.session().cwd(), projects_dir.as_ref());
                }, 8000ULL));
                pkg_nav_app.packageManagerModal().close();

                pkg_nav_app.session().stop();
                if (prev_mods_env.has_value()) {
                    keel::discard(keel::env_set("NUMKIT_MODULES_PATH", prev_mods_env->as_ref()));
                } else {
                    keel::discard(keel::env_unset("NUMKIT_MODULES_PATH"));
                }
            }

            keel::discard(keel::fs_remove_all(outer_dir.as_ref()));
        }
    }

    CHECK(keel::validate_heap());
    CHECK(keel::memory_stats().violation_count == 0u);

    if (g_failures == 0) {
        keel::println("[PASS] test_ide: all 58 end-to-end IDE integration scenarios passed.");
        return 0;
    }
    keel::eprintln("[FAIL] test_ide: {} assertion(s) failed.", g_failures);
    return 1;
}
