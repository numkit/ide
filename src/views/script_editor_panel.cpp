#include <numkit/ide/views/script_editor_panel.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/tab_bar.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/format.h>
#include <keel/fs.h>

namespace numkit::ide {

namespace {

[[nodiscard]] bool isSectionHeaderLine(const guikit::TextDocument& doc, keel::usize line_idx) {
    keel::String line_str;
    doc.ReadLine(line_idx, line_str);
    const keel::StringRef trimmed = line_str.as_ref().trim_left();
    return trimmed.starts_with("%%");
}

} // namespace

ScriptEditorPanel::ScriptEditorPanel() {
    newUntitled(
        "% NumKit Script Editor\n"
        "A = magic(5);\n"
        "d = det(A);\n"
        "disp(d);\n"
    );
}

void ScriptEditorPanel::newUntitled(keel::StringRef initial_code) {
    keel::Arc<ScriptDocument> doc = keel::make_arc<ScriptDocument>();
    doc->title = keel::format("Untitled{}.m", m_untitledCounter++);
    if (!initial_code.empty()) {
        doc->text_doc.SetText(initial_code);
    }
    doc->saved_revision = doc->text_doc.Revision();
    doc->last_edit_revision = doc->saved_revision;
    doc->syntax_checked_revision = initial_code.empty() ? doc->saved_revision : 0u;
    m_docs.push_back(keel::move(doc));
    m_activeTab = keel::as<keel::i32>(m_docs.size() - 1u);
}

bool ScriptEditorPanel::openFile(keel::StringRef path) {
    const keel::String norm = keel::path_normalize(path);
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (m_docs[i]->file_path == norm) {
            m_activeTab = keel::as<keel::i32>(i);
            return true;
        }
    }

    auto text_res = keel::fs_read_text(norm.as_ref());
    if (!text_res.is_ok()) {
        m_ioError = keel::format("Failed to open '{}'", norm);
        return false;
    }

    keel::Arc<ScriptDocument> doc = keel::make_arc<ScriptDocument>();
    doc->file_path = norm.clone();
    doc->title = keel::String::from(keel::path_basename(norm.as_ref()));
    doc->text_doc.SetText(text_res.value().as_ref());
    doc->saved_revision = doc->text_doc.Revision();
    doc->last_edit_revision = doc->saved_revision;
    doc->syntax_checked_revision = 0u;
    m_docs.push_back(keel::move(doc));
    m_activeTab = keel::as<keel::i32>(m_docs.size() - 1u);
    m_ioError.clear();
    return true;
}

void ScriptEditorPanel::closeDocument(keel::usize idx) noexcept {
    if (idx >= m_docs.size()) return;
    m_docs.erase(idx);
    if (m_docs.empty()) {
        m_activeTab = 0;
    } else if (m_activeTab >= keel::as<keel::i32>(m_docs.size())) {
        m_activeTab = keel::as<keel::i32>(m_docs.size()) - 1;
    }
}

bool ScriptEditorPanel::saveDocument(keel::usize idx, guikit::MainWindow* window, SavedCallback on_saved) {
    if (idx >= m_docs.size()) return false;
    ScriptDocument& doc = *m_docs[idx];

    if (doc.file_path.empty()) {
        if (window == nullptr) {
            m_ioError = keel::String::from("Cannot save untitled buffer without a file path");
            return false;
        }
        guikit::FileDialogOptions fopts;
        fopts.kind = guikit::FileDialogKind::SaveFile;
        fopts.title = "Save NumKit Script";
        fopts.defaultName = doc.title.as_ref();
        const guikit::FileDialogResult res = window->ShowFileDialog(fopts);
        if (!res.accepted || res.paths.empty()) {
            return false;
        }
        doc.file_path = keel::path_normalize(res.paths[0u].as_ref());
        doc.title = keel::String::from(keel::path_basename(doc.file_path.as_ref()));
    }

    const keel::String content = doc.text_doc.ToString();
    const keel::Error err = keel::fs_write_text_atomic(doc.file_path.as_ref(), content.as_ref());
    if (!err.is_ok()) {
        m_ioError = keel::format("Failed to save '{}'", doc.file_path);
        return false;
    }

    doc.saved_revision = doc.text_doc.Revision();
    m_ioError.clear();
    if (on_saved) {
        on_saved();
    }
    return true;
}

bool ScriptEditorPanel::saveActiveDocument(guikit::MainWindow* window, SavedCallback on_saved) {
    if (m_activeTab < 0 || keel::as<keel::usize>(m_activeTab) >= m_docs.size()) {
        return false;
    }
    return saveDocument(keel::as<keel::usize>(m_activeTab), window, keel::move(on_saved));
}

ScriptDocument* ScriptEditorPanel::activeDocument() noexcept {
    if (m_activeTab >= 0 && keel::as<keel::usize>(m_activeTab) < m_docs.size()) {
        return m_docs[keel::as<keel::usize>(m_activeTab)].get();
    }
    return nullptr;
}

const ScriptDocument* ScriptEditorPanel::activeDocument() const noexcept {
    if (m_activeTab >= 0 && keel::as<keel::usize>(m_activeTab) < m_docs.size()) {
        return m_docs[keel::as<keel::usize>(m_activeTab)].get();
    }
    return nullptr;
}

keel::Array<keel::u16> ScriptEditorPanel::collectU16Breakpoints(const ScriptDocument& doc) const {
    keel::Array<keel::u16> out;
    out.reserve(doc.breakpoints.size());
    for (keel::usize i = 0u; i < doc.breakpoints.size(); ++i) {
        if (doc.breakpoints[i] > 0u && doc.breakpoints[i] <= 65535u) {
            out.push_back(keel::as<keel::u16>(doc.breakpoints[i]));
        }
    }
    return out;
}

void ScriptEditorPanel::addWatch(keel::StringRef expr) {
    const keel::StringRef trimmed = expr.trim_left().trim_right();
    if (trimmed.empty()) return;
    for (keel::usize i = 0u; i < m_watches.size(); ++i) {
        if (m_watches[i] == trimmed) return;
    }
    m_watches.push_back(keel::String::from(trimmed));
}

void ScriptEditorPanel::dispatchDebugAction(
    EngineSession& session,
    ScriptDocument& doc,
    WireDebugAction action
) {
    DebugStepRequest sreq;
    sreq.action = action;
    sreq.breakpoints = collectU16Breakpoints(doc);
    sreq.stop_on_error = m_stopOnError;
    sreq.watches.reserve(m_watches.size());
    for (keel::usize i = 0u; i < m_watches.size(); ++i) {
        sreq.watches.push_back(m_watches[i].clone());
    }
    (void)session.debugStep(sreq);
}

void ScriptEditorPanel::runActiveScript(EngineSession& session, bool force_debug_step) {
    ScriptDocument* doc = activeDocument();
    if (!doc || !session.isConnected()) return;

    const keel::String code = doc->text_doc.ToString();
    const keel::StringRef fpath = doc->file_path.as_ref();
    const keel::StringRef fdir = fpath.empty() ? session.cwd() : keel::path_dirname(fpath);

    const bool use_debugger = force_debug_step || !doc->breakpoints.empty() || m_stopOnError;
    if (use_debugger) {
        DebugStartRequest dreq;
        dreq.code = code.clone();
        dreq.script_dir = keel::String::from(fdir);
        dreq.script_file = fpath.empty() ? doc->title.clone() : keel::String::from(fpath);
        dreq.breakpoints = collectU16Breakpoints(*doc);
        dreq.stop_on_error = m_stopOnError;
        dreq.step_first_line = force_debug_step;
        dreq.watches.reserve(m_watches.size());
        for (keel::usize i = 0u; i < m_watches.size(); ++i) {
            dreq.watches.push_back(m_watches[i].clone());
        }
        (void)session.debugStart(dreq);
    } else {
        (void)session.eval(
            code.as_ref(),
            false,
            fdir,
            fpath.empty() ? doc->title.as_ref() : fpath
        );
    }
}

void ScriptEditorPanel::runActiveSection(EngineSession& session) {
    ScriptDocument* doc = activeDocument();
    if (!doc || !session.isConnected()) return;

    const keel::usize n_lines = doc->text_doc.LineCount();
    if (n_lines == 0u) return;

    const keel::usize cur0 = (doc->cursor_line > 0u)
        ? keel::min(doc->cursor_line - 1u, n_lines - 1u)
        : 0u;

    keel::usize start_line = 0u;
    for (keel::usize l = cur0 + 1u; l > 0u; --l) {
        if (isSectionHeaderLine(doc->text_doc, l - 1u)) {
            start_line = l - 1u;
            break;
        }
    }

    keel::usize end_line = n_lines - 1u;
    for (keel::usize l = cur0 + 1u; l < n_lines; ++l) {
        if (isSectionHeaderLine(doc->text_doc, l)) {
            end_line = l - 1u;
            break;
        }
    }

    const guikit::TextLineRange r0 = doc->text_doc.LineByteRange(start_line);
    const guikit::TextLineRange r1 = doc->text_doc.LineByteRange(end_line);
    const keel::usize byte_start = r0.startByte;
    const keel::usize byte_end = r1.startByte + r1.totalBytes;
    if (byte_end <= byte_start) return;

    keel::String snippet;
    doc->text_doc.ReadSlice(byte_start, byte_end - byte_start, snippet);

    const keel::StringRef fpath = doc->file_path.as_ref();
    const keel::StringRef fdir = fpath.empty() ? session.cwd() : keel::path_dirname(fpath);
    (void)session.eval(snippet.as_ref(), false, fdir, {});
}

void ScriptEditorPanel::render(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    SavedCallback on_saved
) {
    if (auto root = guikit::Column(ui, {
        .gap = 4.0f,
        .padding = guikit::Padding::All(4.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        if (m_docs.empty()) {
            if (auto bar = guikit::Row(ui, {.gap = 6.0f, .padding = guikit::Padding::Symmetric(6.0f, 4.0f)})) {
                if (guikit::Button(ui, {.text = "New Script", .icon = guikit::Icon::Plus(), .size = guikit::UiSize::Sm})) {
                    newUntitled();
                }
            }
            if (auto empty = guikit::Column(ui, {
                .align = guikit::Alignment::Center,
                .justify = guikit::Justify::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            })) {
                guikit::Text(ui, "Open a .m script from Current Folder or create a New Script.",
                             {.role = guikit::TextRole::BodyMedium, .variant = guikit::UiVariant::Muted});
            }
            return;
        }

        m_activeTab = keel::clamp(m_activeTab, 0, keel::as<keel::i32>(m_docs.size()) - 1);

        // ── 1. Document Tabs ────────────────────────────────────────────────
        keel::Array<guikit::TabItem> tabs;
        tabs.reserve(m_docs.size());
        for (keel::usize i = 0u; i < m_docs.size(); ++i) {
            const ScriptDocument& d = *m_docs[i];
            tabs.push_back(guikit::TabItem{
                .text = d.isDirty() ? ui.Format("{} *", d.title) : d.title.as_ref(),
                .closable = true
            });
        }
        const guikit::TabBarResponse tab_res = guikit::TabBar(ui, m_activeTab, tabs.as_ref(), {
            .style = guikit::TabBarStyle::Card,
            .size = guikit::UiSize::Sm
        });
        if (tab_res.closedIndex.has_value()) {
            closeDocument(*tab_res.closedIndex);
            if (m_docs.empty()) return;
            m_activeTab = keel::clamp(m_activeTab, 0, keel::as<keel::i32>(m_docs.size()) - 1);
        }

        ScriptDocument& doc = *m_docs[keel::as<keel::usize>(m_activeTab)];
        const bool paused = session.isDebugPaused();

        // ── 2. Editor & Debugger Toolbar ────────────────────────────────────
        if (auto tb = guikit::Row(ui, {
            .gap = 4.0f,
            .padding = guikit::Padding::Symmetric(4.0f, 2.0f),
            .align = guikit::Alignment::Center
        })) {
            if (guikit::Button(ui, {
                .icon = guikit::Icon::Plus(),
                .square = true,
                .tooltip = "New Script",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                newUntitled();
            }

            if (guikit::Button(ui, {
                .text = "Save",
                .icon = guikit::Icon::Save(),
                .disabled = !doc.isDirty() && !doc.file_path.empty(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Outline
            })) {
                if (saveDocument(keel::as<keel::usize>(m_activeTab), window) && on_saved) {
                    on_saved();
                }
            }

            guikit::Separator(ui, {.orientation = guikit::Orientation::Vertical, .extentRatio = 0.7f});

            if (paused) {
                if (guikit::Button(ui, {
                    .text = "Continue",
                    .icon = guikit::Icon::DebugContinue(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Soft,
                    .variant = guikit::UiVariant::Success
                })) {
                    dispatchDebugAction(session, doc, WireDebugAction::Continue);
                }
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::StepOver(),
                    .square = true,
                    .tooltip = "Step Over (F10)",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    dispatchDebugAction(session, doc, WireDebugAction::StepOver);
                }
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::StepInto(),
                    .square = true,
                    .tooltip = "Step Into (F11)",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    dispatchDebugAction(session, doc, WireDebugAction::StepInto);
                }
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::StepOut(),
                    .square = true,
                    .tooltip = "Step Out (Shift+F11)",
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    dispatchDebugAction(session, doc, WireDebugAction::StepOut);
                }
                if (guikit::Button(ui, {
                    .text = "Stop",
                    .icon = guikit::Icon::Stop(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Soft,
                    .variant = guikit::UiVariant::Danger
                })) {
                    dispatchDebugAction(session, doc, WireDebugAction::Stop);
                }
            } else {
                if (guikit::Button(ui, {
                    .text = "Run",
                    .icon = guikit::Icon::Play(),
                    .disabled = !session.isConnected() || session.isBusy(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Soft,
                    .variant = guikit::UiVariant::Primary
                })) {
                    runActiveScript(session, false);
                }
                if (guikit::Button(ui, {
                    .text = "Run Section",
                    .disabled = !session.isConnected() || session.isBusy(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    runActiveSection(session);
                }
                if (guikit::Button(ui, {
                    .text = "Step In",
                    .icon = guikit::Icon::StepInto(),
                    .disabled = !session.isConnected() || session.isBusy(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Outline
                })) {
                    runActiveScript(session, true);
                }
            }

            if (guikit::Button(ui, {
                .text = "Stop on Error",
                .active = m_stopOnError,
                .size = guikit::UiSize::Sm,
                .style = m_stopOnError ? guikit::ButtonStyle::Soft : guikit::ButtonStyle::Ghost,
                .variant = m_stopOnError ? guikit::UiVariant::Warning : guikit::UiVariant::Default
            })) {
                m_stopOnError = !m_stopOnError;
            }

            guikit::Spacer(ui);

            if (!doc.diagnostics.empty()) {
                guikit::Tag(ui, ui.Format("{} error(s)", doc.diagnostics.size()), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }
            if (!m_ioError.empty()) {
                guikit::Tag(ui, m_ioError.as_ref(), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }
        }

        // ── 3. Debounced Syntax Check Scheduling ────────────────────────────
        const keel::u64 cur_rev = doc.text_doc.Revision();
        const keel::f64 now_sec = ui.GetCurrentTimeSec();
        if (cur_rev != doc.last_edit_revision) {
            doc.last_edit_revision = cur_rev;
            doc.last_edit_sec = now_sec;
        }
        if (cur_rev != doc.syntax_checked_revision &&
            !doc.syntax_check_pending &&
            session.isConnected() &&
            (now_sec - doc.last_edit_sec) >= 0.25) {
            doc.syntax_check_pending = true;
            keel::Arc<bool> alive = doc.alive;
            ScriptDocument* doc_ptr = &doc;
            const keel::u64 checked_rev = cur_rev;
            const keel::String code_copy = doc.text_doc.ToString();
            const keel::u32 req_id = session.checkSyntax(
                code_copy.as_ref(),
                [alive, doc_ptr, checked_rev](keel::u32, CheckSyntaxResponse cr) {
                    if (!*alive) return;
                    doc_ptr->syntax_check_pending = false;
                    doc_ptr->syntax_checked_revision = checked_rev;
                    doc_ptr->diagnostics = keel::move(cr.diagnostics);
                }
            );
            if (req_id == 0u) {
                doc.syntax_check_pending = false;
            }
        }

        // ── 4. Assemble CodeDiagnostics & Hover Debug Vars ──────────────────
        m_diagCodeOwners.clear();
        m_diagMsgOwners.clear();
        keel::Array<guikit::CodeDiagnostic> gui_diags;
        const keel::StringRef doc_id = doc.file_path.empty() ? doc.title.as_ref() : doc.file_path.as_ref();

        for (keel::usize i = 0u; i < doc.diagnostics.size(); ++i) {
            const WireDiagnostic& wd = doc.diagnostics[i];
            m_diagCodeOwners.push_back(wd.code.clone());
            m_diagMsgOwners.push_back(wd.message.clone());
            gui_diags.push_back(guikit::CodeDiagnostic{
                .line = keel::max<keel::usize>(1u, wd.line),
                .startCol = wd.col,
                .endCol = wd.end_col,
                .severity = (wd.severity == WireDiagSeverity::Warning)
                    ? guikit::DiagnosticSeverity::Warning
                    : ((wd.severity == WireDiagSeverity::Info)
                        ? guikit::DiagnosticSeverity::Info
                        : guikit::DiagnosticSeverity::Error),
                .message = m_diagMsgOwners.back().as_ref(),
                .code = m_diagCodeOwners.back().as_ref()
            });
        }

        // Merge paused error-pause diagnostic or last runtime Eval error for this script
        const DebugStateResponse& dbg = session.debugState();
        if (paused && dbg.at_error_pause && !dbg.error_msg.empty() &&
            (dbg.script_file.empty() || dbg.script_file == doc_id)) {
            m_diagMsgOwners.push_back(dbg.error_msg.clone());
            gui_diags.push_back(guikit::CodeDiagnostic{
                .line = keel::max<keel::usize>(1u, dbg.line),
                .severity = guikit::DiagnosticSeverity::Error,
                .message = m_diagMsgOwners.back().as_ref(),
                .code = "runtime"
            });
        } else if (!session.lastEvalResponse().ok &&
                   !session.lastEvalResponse().cancelled &&
                   session.lastEvalResponse().error_line > 0 &&
                   session.lastEvalScriptFile() == doc_id) {
            m_diagCodeOwners.push_back(session.lastEvalResponse().error_id.clone());
            m_diagMsgOwners.push_back(session.lastEvalResponse().error_msg.clone());
            gui_diags.push_back(guikit::CodeDiagnostic{
                .line = keel::as<keel::usize>(session.lastEvalResponse().error_line),
                .startCol = keel::as<keel::u32>(keel::max(0, session.lastEvalResponse().error_col - 1)),
                .severity = guikit::DiagnosticSeverity::Error,
                .message = m_diagMsgOwners.back().as_ref(),
                .code = m_diagCodeOwners.back().as_ref()
            });
        }

        m_dbgVarNameOwners.clear();
        m_dbgVarValOwners.clear();
        m_dbgVarTypeOwners.clear();
        keel::Array<guikit::CodeDebugVar> dbg_vars;
        if (paused) {
            const auto ws = session.workspace();
            dbg_vars.reserve(ws.size());
            m_dbgVarNameOwners.reserve(ws.size());
            m_dbgVarValOwners.reserve(ws.size());
            m_dbgVarTypeOwners.reserve(ws.size());
            for (keel::usize i = 0u; i < ws.size(); ++i) {
                m_dbgVarNameOwners.push_back(ws[i].name.clone());
                m_dbgVarValOwners.push_back(ws[i].preview.clone());
                m_dbgVarTypeOwners.push_back(ws[i].class_name.clone());
                dbg_vars.push_back(guikit::CodeDebugVar{
                    .name = m_dbgVarNameOwners.back().as_ref(),
                    .value = m_dbgVarValOwners.back().as_ref(),
                    .type = m_dbgVarTypeOwners.back().as_ref()
                });
            }
        }

        keel::usize exec_line = 0u;
        const bool paused_in_doc = paused && (dbg.script_file.empty() || dbg.script_file == doc_id);
        if (paused_in_doc) {
            exec_line = keel::max<keel::usize>(1u, dbg.line);
        }

        // ── 5. GuiKit CodeEditor ────────────────────────────────────────────
        guikit::CodeEditorOptions ed_opts;
        ed_opts.placeholder = "% Write NumKit (.m) code here...";
        ed_opts.showLineNumbers = true;
        ed_opts.wordWrap = false;
        ed_opts.syntax = guikit::SyntaxConfig::Matlab();
        ed_opts.showMinimap = false;
        ed_opts.showStatusBar = true;
        ed_opts.showIndentGuides = true;
        ed_opts.codeFolding = true;
        ed_opts.enableSearch = true;
        ed_opts.highlightOccurrences = true;
        ed_opts.matchBrackets = true;
        ed_opts.enableBreakpoints = true;
        ed_opts.breakpoints = doc.breakpoints;
        ed_opts.executionLine = exec_line;
        ed_opts.showDebugToolbar = paused_in_doc;
        ed_opts.diagnostics = gui_diags.as_ref();
        ed_opts.debugVariables = dbg_vars.as_ref();
        ed_opts.size = guikit::UiSize::Sm;
        ed_opts.width = guikit::SizeMode::Stretch;
        ed_opts.height = guikit::SizeMode::Stretch;

        const guikit::CodeEditorResponse ed_res = guikit::CodeEditor(ui, doc.text_doc, ed_opts);
        doc.cursor_line = ed_res.cursorLine;

        if (ed_res.focused && ui.ConsumeShortcut(guikit::Key::S, true)) {
            if (saveDocument(keel::as<keel::usize>(m_activeTab), window) && on_saved) {
                on_saved();
            }
        }

        switch (ed_res.debugAction) {
            case guikit::CodeDebugAction::Continue:
                if (paused) dispatchDebugAction(session, doc, WireDebugAction::Continue);
                else runActiveScript(session, false);
                break;
            case guikit::CodeDebugAction::StepOver:
                if (paused) dispatchDebugAction(session, doc, WireDebugAction::StepOver);
                else runActiveScript(session, true);
                break;
            case guikit::CodeDebugAction::StepInto:
                if (paused) dispatchDebugAction(session, doc, WireDebugAction::StepInto);
                else runActiveScript(session, true);
                break;
            case guikit::CodeDebugAction::StepOut:
                if (paused) dispatchDebugAction(session, doc, WireDebugAction::StepOut);
                break;
            case guikit::CodeDebugAction::Stop:
                if (paused) dispatchDebugAction(session, doc, WireDebugAction::Stop);
                else session.cancelEval();
                break;
            case guikit::CodeDebugAction::Restart:
                runActiveScript(session, true);
                break;
            case guikit::CodeDebugAction::ToggleBreakpoint:
            case guikit::CodeDebugAction::None:
            default:
                break;
        }

        // ── 6. Debugger Call Stack & Watch Strip ────────────────────────────
        if (paused || !m_watches.empty()) {
            if (auto dbg_row = guikit::Row(ui, {
                .gap = 6.0f,
                .height = 140.0f
            })) {
                // Call Stack (left)
                if (auto stack_card = guikit::Card(ui, {
                    .gap = 4.0f,
                    .padding = guikit::Padding::All(6.0f),
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Stretch,
                    .surface = guikit::SurfaceRole::Flat
                })) {
                    guikit::Text(ui, "Call Stack", {.role = guikit::TextRole::LabelMedium});
                    const guikit::TableColumn scols[] = {
                        {.title = "Function", .width = 0.0f, .flex = 1.5f, .minWidth = 80.0f},
                        {.title = "Line", .width = 64.0f, .minWidth = 48.0f, .align = guikit::Align::End},
                    };
                    guikit::TableOptions sopts;
                    sopts.totalRows = paused ? dbg.frames.size() : 0u;
                    sopts.size = guikit::UiSize::Xs;
                    sopts.stickyHeader = true;
                    sopts.emptyText = "(not paused)";
                    if (auto stbl = guikit::Table(ui, m_stackTableState, scols, sopts)) {
                        while (auto row = stbl.NextRow()) {
                            const keel::usize fidx = row.RowIndex();
                            const WireStackFrame& wf = dbg.frames[fidx];
                            const bool active_frame = (fidx == dbg.selected_depth);
                            stbl.TextCellAt(0u, active_frame ? ui.Format("> {}", wf.function_name) : wf.function_name.as_ref(), {});
                            stbl.TextCellAt(1u, ui.Format("{}", wf.line), {});
                            if (row.Clicked()) {
                                (void)session.debugSelectFrame(keel::as<keel::u32>(fidx));
                            }
                        }
                    }
                }

                // Watch Expressions (right)
                if (auto watch_card = guikit::Card(ui, {
                    .gap = 4.0f,
                    .padding = guikit::Padding::All(6.0f),
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Stretch,
                    .surface = guikit::SurfaceRole::Flat
                })) {
                    if (auto w_add = guikit::Row(ui, {.gap = 4.0f, .align = guikit::Alignment::Center})) {
                        guikit::Text(ui, "Watches", {.role = guikit::TextRole::LabelMedium});
                        const guikit::Response wr = guikit::InputField(ui, m_newWatchBuf, {
                            .placeholder = "Add watch expr...",
                            .size = guikit::UiSize::Xs,
                            .width = guikit::SizeMode::Stretch
                        });
                        const bool add_click = guikit::Button(ui, {
                            .icon = guikit::Icon::Plus(),
                            .square = true,
                            .disabled = m_newWatchBuf.empty(),
                            .size = guikit::UiSize::Xs
                        });
                        if ((wr.submitted || add_click) && !m_newWatchBuf.empty()) {
                            addWatch(m_newWatchBuf.as_ref());
                            m_newWatchBuf.clear();
                            if (paused) {
                                (void)session.debugSelectFrame(dbg.selected_depth);
                            }
                        }
                    }

                    const guikit::TableColumn wcols[] = {
                        {.title = "Expr", .width = 110.0f, .minWidth = 64.0f},
                        {.title = "Value", .width = 0.0f, .flex = 1.6f, .minWidth = 80.0f},
                    };
                    guikit::TableOptions wopts;
                    wopts.totalRows = m_watches.size();
                    wopts.size = guikit::UiSize::Xs;
                    wopts.stickyHeader = true;
                    if (auto wtbl = guikit::Table(ui, m_watchTableState, wcols, wopts)) {
                        while (auto row = wtbl.NextRow()) {
                            const keel::usize wi = row.RowIndex();
                            const keel::StringRef expr_s = m_watches[wi].as_ref();
                            keel::StringRef val_s = "-";
                            if (paused) {
                                for (keel::usize k = 0u; k < dbg.watches.size(); ++k) {
                                    if (dbg.watches[k].expr == expr_s) {
                                        val_s = dbg.watches[k].value.as_ref();
                                        break;
                                    }
                                }
                            }
                            wtbl.TextCellAt(0u, expr_s, {});
                            wtbl.TextCellAt(1u, val_s, {});
                        }
                    }
                }
            }
        }
    }
}

} // namespace numkit::ide
