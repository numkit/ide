#include <numkit/ide/views/panels/script_editor_panel.hpp>

#include <guikit/display/tag.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/utf8.h>

namespace numkit::ide {

namespace {

[[nodiscard]] bool sameScriptPath(keel::StringRef a, keel::StringRef b) {
    if (a.empty() || b.empty()) {
        return false;
    }
    const keel::String na = keel::path_normalize(a);
    const keel::String nb = keel::path_normalize(b);
    if (na.size() != nb.size()) {
        return false;
    }
#if defined(_WIN32)
    for (keel::usize i = 0u; i < na.size(); ++i) {
        if (keel::to_ascii_lower(na[i]) != keel::to_ascii_lower(nb[i])) {
            return false;
        }
    }
    return true;
#else
    return na == nb;
#endif
}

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
    doc->dock_id = keel::format("doc_{}", m_nextDockId++);
    doc->title = keel::format("Untitled{}.m", m_untitledCounter++);
    if (!initial_code.empty()) {
        doc->text_doc.SetText(initial_code);
    }
    doc->saved_revision = doc->text_doc.Revision();
    doc->last_edit_revision = doc->saved_revision;
    doc->syntax_checked_revision = initial_code.empty() ? doc->saved_revision : 0u;
    m_docs.push_back(keel::move(doc));
    m_activeTab = keel::as<keel::i32>(m_docs.size() - 1u);
    m_activationPending = true;
}

bool ScriptEditorPanel::openFile(keel::StringRef path) {
    const keel::String norm = keel::path_normalize(path);
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (m_docs[i]->file_path == norm) {
            m_activeTab = keel::as<keel::i32>(i);
            m_activationPending = true;
            return true;
        }
    }

    auto text_res = keel::fs_read_text(norm.as_ref());
    if (!text_res.is_ok()) {
        m_ioError = keel::format("Failed to open '{}'", norm);
        return false;
    }

    keel::Arc<ScriptDocument> doc = keel::make_arc<ScriptDocument>();
    doc->dock_id = keel::format("doc_{}", m_nextDockId++);
    doc->file_path = norm.clone();
    doc->title = keel::String::from(keel::path_basename(norm.as_ref()));
    doc->text_doc.SetText(text_res.value().as_ref());
    doc->saved_revision = doc->text_doc.Revision();
    doc->last_edit_revision = doc->saved_revision;
    doc->syntax_checked_revision = 0u;
    m_docs.push_back(keel::move(doc));
    m_activeTab = keel::as<keel::i32>(m_docs.size() - 1u);
    m_activationPending = true;
    m_ioError.clear();
    return true;
}

void ScriptEditorPanel::setActiveIndex(keel::i32 idx) noexcept {
    if (m_docs.empty()) {
        m_activeTab = 0;
        return;
    }
    m_activeTab = keel::clamp(idx, 0, keel::as<keel::i32>(m_docs.size()) - 1);
}

bool ScriptEditorPanel::consumeActivationRequest() noexcept {
    const bool pending = m_activationPending;
    m_activationPending = false;
    return pending;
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

bool ScriptEditorPanel::saveDocumentImpl(
    keel::usize idx,
    bool force_prompt,
    guikit::MainWindow* window,
    SavedCallback on_saved
) {
    if (idx >= m_docs.size()) return false;
    ScriptDocument& doc = *m_docs[idx];

    if (force_prompt || doc.file_path.empty()) {
        if (window == nullptr) {
            m_ioError = keel::String::from(
                force_prompt
                    ? "Cannot Save As without a native file dialog"
                    : "Cannot save untitled buffer without a file path"
            );
            return false;
        }
        const guikit::FileDialogFilter filters[2] = {
            {.name = "NumKit / MATLAB Scripts", .pattern = "*.m;*.nk"},
            {.name = "All Files", .pattern = "*.*"}
        };
        guikit::FileDialogOptions fopts;
        fopts.kind = guikit::FileDialogKind::SaveFile;
        fopts.title = force_prompt ? "Save NumKit Script As" : "Save NumKit Script";
        fopts.defaultName = doc.title.as_ref();
        if (!doc.file_path.empty()) {
            fopts.defaultPath = keel::path_dirname(doc.file_path.as_ref());
        }
        fopts.filters = keel::ArrayRef<guikit::FileDialogFilter>(filters, 2u);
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

bool ScriptEditorPanel::saveDocument(keel::usize idx, guikit::MainWindow* window, SavedCallback on_saved) {
    return saveDocumentImpl(idx, false, window, keel::move(on_saved));
}

bool ScriptEditorPanel::saveActiveDocument(guikit::MainWindow* window, SavedCallback on_saved) {
    if (m_activeTab < 0 || keel::as<keel::usize>(m_activeTab) >= m_docs.size()) {
        return false;
    }
    return saveDocument(keel::as<keel::usize>(m_activeTab), window, keel::move(on_saved));
}

bool ScriptEditorPanel::saveDocumentAs(keel::usize idx, guikit::MainWindow* window, SavedCallback on_saved) {
    return saveDocumentImpl(idx, true, window, keel::move(on_saved));
}

bool ScriptEditorPanel::saveActiveDocumentAs(guikit::MainWindow* window, SavedCallback on_saved) {
    if (m_activeTab < 0 || keel::as<keel::usize>(m_activeTab) >= m_docs.size()) {
        return false;
    }
    return saveDocumentAs(keel::as<keel::usize>(m_activeTab), window, keel::move(on_saved));
}

keel::String ScriptEditorPanel::resolvePausedFilePath(const EngineSession& session) {
    if (!session.isDebugPaused()) {
        return {};
    }
    const DebugStateResponse& dbg = session.debugState();
    if (dbg.selected_depth < dbg.frames.size() && !dbg.frames[dbg.selected_depth].file.empty()) {
        return keel::path_normalize(dbg.frames[dbg.selected_depth].file.as_ref());
    }
    keel::StringRef fn_name = dbg.function_name.as_ref();
    if (dbg.selected_depth < dbg.frames.size()) {
        fn_name = dbg.frames[dbg.selected_depth].function_name.as_ref();
    }

    if (!fn_name.empty() && fn_name != "<script>") {
        const keel::String candidate_name = keel::format("{}.m", fn_name);
        if (!dbg.script_file.empty()) {
            const keel::StringRef script_dir = keel::path_dirname(dbg.script_file.as_ref());
            if (!script_dir.empty()) {
                keel::String cand = keel::path_normalize(keel::path_join(script_dir, candidate_name.as_ref()));
                if (keel::fs_is_file(cand.as_ref())) {
                    return cand;
                }
            }
        }
        if (!session.cwd().empty()) {
            keel::String cand = keel::path_normalize(keel::path_join(session.cwd(), candidate_name.as_ref()));
            if (keel::fs_is_file(cand.as_ref())) {
                return cand;
            }
        }
    }

    if (!dbg.script_file.empty()) {
        return keel::path_normalize(dbg.script_file.as_ref());
    }
    return {};
}

keel::usize ScriptEditorPanel::resolvePausedLine(const EngineSession& session) noexcept {
    if (!session.isDebugPaused()) {
        return 0u;
    }
    const DebugStateResponse& dbg = session.debugState();
    if (dbg.selected_depth < dbg.frames.size() && dbg.frames[dbg.selected_depth].line > 0u) {
        return keel::as<keel::usize>(dbg.frames[dbg.selected_depth].line);
    }
    return keel::max<keel::usize>(1u, dbg.line);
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

void ScriptEditorPanel::dispatchDebugAction(EngineSession& session, WireDebugAction action) {
    if (ScriptDocument* doc = activeDocument()) {
        dispatchDebugActionForDoc(session, *doc, action);
        return;
    }
    DebugStepRequest sreq;
    sreq.action = action;
    sreq.stop_on_error = m_stopOnError;
    (void)session.debugStep(sreq);
}

void ScriptEditorPanel::dispatchDebugActionForDoc(
    EngineSession& session,
    ScriptDocument& doc,
    WireDebugAction action
) {
    DebugStepRequest sreq;
    sreq.action = action;
    sreq.breakpoints = collectU16Breakpoints(doc);
    sreq.stop_on_error = m_stopOnError;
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

void ScriptEditorPanel::renderDocument(
    guikit::Context& ui,
    ScriptDocument& doc,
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
        const bool paused = session.isDebugPaused();

        // ── 1. Compact Diagnostics / I/O Error Banner (only when non-empty) ─
        if (!doc.diagnostics.empty() || !m_ioError.empty()) {
            if (auto err_row = guikit::Row(ui, {
                .gap = 6.0f,
                .padding = guikit::Padding::Symmetric(4.0f, 2.0f),
                .align = guikit::Alignment::Center
            })) {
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
        const keel::String paused_file = resolvePausedFilePath(session);
        const bool paused_in_doc = paused && (paused_file.empty() || paused_file == doc_id);
        const keel::usize paused_line = paused_in_doc ? resolvePausedLine(session) : 0u;

        if (paused_in_doc && dbg.at_error_pause && !dbg.error_msg.empty()) {
            m_diagMsgOwners.push_back(dbg.error_msg.clone());
            gui_diags.push_back(guikit::CodeDiagnostic{
                .line = keel::max<keel::usize>(1u, paused_line),
                .severity = guikit::DiagnosticSeverity::Error,
                .message = m_diagMsgOwners.back().as_ref(),
                .code = "runtime"
            });
        } else if (!session.lastEvalResponse().ok &&
                   !session.lastEvalResponse().cancelled) {
            const EvalResponse& er = session.lastEvalResponse();
            keel::usize matched_line = 0u;
            keel::u32 matched_col = 0u;
            bool matched_innermost = false;

            for (keel::usize si = 0u; si < er.error_stack.size(); ++si) {
                const WireStackFrame& fr = er.error_stack[si];
                if (fr.line > 0u && sameScriptPath(fr.file.as_ref(), doc_id)) {
                    matched_line = keel::as<keel::usize>(fr.line);
                    matched_col = (si == 0u && fr.col > 0u) ? (fr.col - 1u) : 0u;
                    matched_innermost = (si == 0u);
                    break;
                }
            }

            if (matched_line == 0u && er.error_line > 0) {
                const keel::StringRef fallback_file = !er.error_file.empty()
                    ? er.error_file.as_ref()
                    : session.lastEvalScriptFile();
                if (sameScriptPath(fallback_file, doc_id)) {
                    matched_line = keel::as<keel::usize>(er.error_line);
                    matched_col = keel::as<keel::u32>(keel::max(0, er.error_col - 1));
                    matched_innermost = true;
                }
            }

            if (matched_line > 0u) {
                m_diagCodeOwners.push_back(er.error_id.clone());
                if (matched_innermost || er.error_stack.empty() || er.error_stack[0u].function_name.empty()) {
                    m_diagMsgOwners.push_back(er.error_msg.clone());
                } else {
                    m_diagMsgOwners.push_back(
                        keel::format("{} (in {})", er.error_msg, er.error_stack[0u].function_name)
                    );
                }
                gui_diags.push_back(guikit::CodeDiagnostic{
                    .line = matched_line,
                    .startCol = matched_col,
                    .severity = guikit::DiagnosticSeverity::Error,
                    .message = m_diagMsgOwners.back().as_ref(),
                    .code = m_diagCodeOwners.back().as_ref()
                });
            }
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

        const keel::usize exec_line = paused_in_doc ? paused_line : 0u;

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
        ed_opts.breakpointPlacement = guikit::BreakpointPlacement::AfterLineNumbers;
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

        if (ed_res.focused) {
            if (ui.ConsumeShortcut(guikit::KeyChord::Primary(guikit::Key::S, true))) {
                for (keel::usize i = 0u; i < m_docs.size(); ++i) {
                    if (m_docs[i].get() == &doc) {
                        if (saveDocumentAs(i, window) && on_saved) {
                            on_saved();
                        }
                        break;
                    }
                }
            } else if (ui.ConsumeShortcut(guikit::KeyChord::Primary(guikit::Key::S))) {
                for (keel::usize i = 0u; i < m_docs.size(); ++i) {
                    if (m_docs[i].get() == &doc) {
                        if (saveDocument(i, window) && on_saved) {
                            on_saved();
                        }
                        break;
                    }
                }
            } else if (ui.ConsumeShortcut(guikit::KeyChord::Primary(guikit::Key::Enter)) &&
                       session.isConnected() && !session.isBusy() && !paused) {
                runActiveSection(session);
            }
        }

        switch (ed_res.debugAction) {
            case guikit::CodeDebugAction::Continue:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::Continue);
                else runActiveScript(session, false);
                break;
            case guikit::CodeDebugAction::StepOver:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::StepOver);
                else runActiveScript(session, true);
                break;
            case guikit::CodeDebugAction::StepInto:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::StepInto);
                else runActiveScript(session, true);
                break;
            case guikit::CodeDebugAction::StepOut:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::StepOut);
                break;
            case guikit::CodeDebugAction::Stop:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::Stop);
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
    }
}

} // namespace numkit::ide
