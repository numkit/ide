#include <numkit/ide/views/panels/script_editor_panel.hpp>

#include <guikit/backend/system_dialogs.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/surfaces/dock_area.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/math.h>
#include <keel/number.h>
#include <keel/utf8.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::String canonicalScriptPath(keel::StringRef raw) {
    const keel::StringRef trimmed = raw.trim();
    if (trimmed.empty()) {
        return {};
    }
    auto real_res = keel::fs_realpath(trimmed);
    if (real_res.is_ok()) {
        return keel::path_normalize(real_res.value().as_ref());
    }
    auto weak_res = keel::fs_weakly_canonical(trimmed);
    if (weak_res.is_ok()) {
        return keel::path_normalize(weak_res.value().as_ref());
    }
    return keel::path_normalize(trimmed);
}

[[nodiscard]] bool sameScriptPath(keel::StringRef a, keel::StringRef b) noexcept {
    if (a.empty() || b.empty()) {
        return false;
    }
    if (keel::path_normalize_buf(a).as_ref() == keel::path_normalize_buf(b).as_ref()) {
        return true;
    }
    return keel::fs_same_file(a, b);
}

[[nodiscard]] bool isSectionHeaderLine(const guikit::TextDocument& doc, keel::usize line_idx) {
    keel::String line_str;
    doc.ReadLine(line_idx, line_str);
    const keel::StringRef trimmed = line_str.as_ref().trim_left();
    return trimmed.starts_with("%%");
}

[[nodiscard]] bool isNkScriptName(keel::StringRef path_or_title) noexcept {
    return keel::ascii_equals_ignore_case(keel::path_extension(path_or_title), ".nk");
}

[[nodiscard]] guikit::SyntaxConfig makeNkSyntaxConfig() noexcept {
    static constexpr keel::StringRef kNkKeywords[] = {
        "pub", "struct", "enum", "fn", "ref", "return",
        "if", "else", "match", "for", "in", "while",
        "break", "continue", "try", "catch", "defer",
        "true", "false", "none", "end"
    };
    static constexpr keel::StringRef kNkTypes[] = {
        "bool", "i8", "i16", "i32", "i64",
        "u8", "u16", "u32", "u64",
        "f32", "f64", "c32", "c64",
        "str", "mat", "opt", "list", "dict", "any", "range", "Error"
    };
    static constexpr keel::StringRef kNkBuiltins[] = {
        "use", "print", "disp", "numel", "size", "zeros", "ones",
        "linspace", "fft", "abs", "log10", "max", "min", "sum",
        "mean", "sin", "cos", "sqrt", "exp", "pi", "inf", "nan"
    };
    guikit::SyntaxConfig cfg{};
    cfg.enabled = true;
    cfg.languageName = "NK";
    cfg.keywords = keel::ArrayRef<keel::StringRef>(kNkKeywords, sizeof(kNkKeywords) / sizeof(kNkKeywords[0]));
    cfg.types = keel::ArrayRef<keel::StringRef>(kNkTypes, sizeof(kNkTypes) / sizeof(kNkTypes[0]));
    cfg.builtins = keel::ArrayRef<keel::StringRef>(kNkBuiltins, sizeof(kNkBuiltins) / sizeof(kNkBuiltins[0]));
    cfg.lineComment = "//";
    cfg.blockCommentStart = "/*";
    cfg.blockCommentEnd = "*/";
    cfg.preprocessorPrefix = '\0';
    cfg.highlightStrings = true;
    cfg.singleQuoteStrings = false;
    cfg.backtickStrings = true;
    cfg.transposeApostrophe = true;
    cfg.highlightNumbers = true;
    cfg.highlightFunctions = true;
    cfg.highlightPunctuation = true;
    return cfg;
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

ScriptEditorPanel::~ScriptEditorPanel() noexcept {
    if (m_panelAlive) {
        *m_panelAlive = false;
    }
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
    doc->controller.SetZoom(m_editorZoom);
    applyRegistryBreakpointsToDoc(*doc);
    ScriptDocument* raw_doc = doc.get();
    m_docs.push_back(keel::move(doc));
    m_activeTab = keel::as<keel::i32>(m_docs.size() - 1u);
    m_activationPending = true;
    requestDocumentFocus(*raw_doc);
}

bool ScriptEditorPanel::openFile(keel::StringRef path) {
    if (path.empty()) {
        return false;
    }
    const keel::String norm = canonicalScriptPath(path);
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (!m_docs[i]->file_path.empty() &&
            sameScriptPath(m_docs[i]->file_path.as_ref(), norm.as_ref())) {
            m_activeTab = keel::as<keel::i32>(i);
            m_activationPending = true;
            requestDocumentFocus(*m_docs[i]);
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
    doc->controller.SetZoom(m_editorZoom);
    applyRegistryBreakpointsToDoc(*doc);
    ScriptDocument* raw_doc = doc.get();
    m_docs.push_back(keel::move(doc));
    m_activeTab = keel::as<keel::i32>(m_docs.size() - 1u);
    m_activationPending = true;
    requestDocumentFocus(*raw_doc);
    m_ioError.clear();
    return true;
}

bool ScriptEditorPanel::restoreSavedFiles(
    keel::ArrayRef<IdeSavedOpenFile> saved_files,
    keel::StringRef active_file
) {
    if (saved_files.empty()) {
        return false;
    }

    keel::Array<keel::Arc<ScriptDocument>> restored;
    restored.reserve(saved_files.size());
    keel::u64 max_dock_num = keel::max<keel::u64>(1u, m_nextDockId);

    for (keel::usize i = 0u; i < saved_files.size(); ++i) {
        const IdeSavedOpenFile& sf = saved_files[i];
        if (sf.path.empty() || !keel::fs_is_file(sf.path.as_ref())) {
            continue;
        }
        const keel::String norm = canonicalScriptPath(sf.path.as_ref());

        bool duplicate = false;
        for (keel::usize j = 0u; j < restored.size(); ++j) {
            if (sameScriptPath(restored[j]->file_path.as_ref(), norm.as_ref())) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }

        auto text_res = keel::fs_read_text(norm.as_ref());
        if (!text_res.is_ok()) {
            continue;
        }

        keel::String chosen_dock_id;
        if (!sf.dock_id.empty() &&
            sf.dock_id.as_ref().starts_with("doc_") &&
            guikit::DockLayout::IsValidPanelId(sf.dock_id.as_ref())) {
            bool id_taken = false;
            for (keel::usize j = 0u; j < restored.size(); ++j) {
                if (restored[j]->dock_id == sf.dock_id) {
                    id_taken = true;
                    break;
                }
            }
            if (!id_taken) {
                chosen_dock_id = sf.dock_id.clone();
                if (const auto parsed = keel::parse_u64(sf.dock_id.as_ref().substr(4u)); parsed.is_ok()) {
                    max_dock_num = keel::max(max_dock_num, parsed.value() + 1u);
                }
            }
        }
        if (chosen_dock_id.empty()) {
            chosen_dock_id = keel::format("doc_{}", max_dock_num++);
        }

        keel::Arc<ScriptDocument> doc = keel::make_arc<ScriptDocument>();
        doc->dock_id = keel::move(chosen_dock_id);
        doc->file_path = norm.clone();
        doc->title = keel::String::from(keel::path_basename(norm.as_ref()));
        doc->text_doc.SetText(text_res.value().as_ref());
        doc->saved_revision = doc->text_doc.Revision();
        doc->last_edit_revision = doc->saved_revision;
        doc->syntax_checked_revision = 0u;

        const keel::usize line_count = keel::max<keel::usize>(1u, doc->text_doc.LineCount());
        applyRegistryBreakpointsToDoc(*doc);
        for (keel::usize b = 0u; b < sf.breakpoints.size(); ++b) {
            const keel::usize bp_line = keel::as<keel::usize>(sf.breakpoints[b]);
            if (bp_line >= 1u && bp_line <= line_count) {
                bool exists = false;
                for (keel::usize k = 0u; k < doc->breakpoints.size(); ++k) {
                    if (doc->breakpoints[k] == bp_line) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    doc->breakpoints.push_back(bp_line);
                }
            }
        }
        if (!doc->breakpoints.empty()) {
            recordBreakpointsForFile(doc->file_path.as_ref(), doc->breakpoints.as_ref());
        }

        const keel::usize clamped_line = keel::clamp<keel::usize>(
            keel::as<keel::usize>(sf.cursor_line), 1u, line_count
        );
        const keel::usize clamped_col = keel::max<keel::usize>(1u, keel::as<keel::usize>(sf.cursor_col));
        doc->cursor_line = clamped_line;
        doc->cursor_col = clamped_col;
        doc->controller.SetZoom(m_editorZoom);
        doc->controller.NavigateTo(clamped_line, clamped_col);
        if (sf.scroll_x > 0.0 || sf.scroll_y > 0.0) {
            doc->controller.SetScroll(sf.scroll_x, sf.scroll_y);
        }

        restored.push_back(keel::move(doc));
    }

    if (restored.empty()) {
        return false;
    }

    m_docs = keel::move(restored);
    m_nextDockId = keel::max(m_nextDockId, max_dock_num);

    keel::i32 active_idx = 0;
    if (!active_file.empty()) {
        for (keel::usize i = 0u; i < m_docs.size(); ++i) {
            if (sameScriptPath(m_docs[i]->file_path.as_ref(), active_file)) {
                active_idx = keel::as<keel::i32>(i);
                break;
            }
        }
    }
    m_activeTab = active_idx;
    m_activationPending = true;
    requestDocumentFocus(*m_docs[keel::as<keel::usize>(active_idx)]);
    m_ioError.clear();
    return true;
}

void ScriptEditorPanel::notifyPathRelocated(keel::StringRef old_path, keel::StringRef new_path, bool is_dir) {
    if (old_path.empty() || new_path.empty()) {
        return;
    }
    keel::String old_norm = keel::path_normalize(old_path);
    while (old_norm.size() > 1u && old_norm.back() == '/') {
        old_norm = keel::String::from(old_norm.as_ref().substr(0u, old_norm.size() - 1u));
    }
    auto real_new = keel::fs_realpath(new_path);
    keel::String new_norm = real_new.is_ok()
        ? keel::move(real_new.value())
        : keel::path_normalize(new_path);
    while (new_norm.size() > 1u && new_norm.back() == '/') {
        new_norm = keel::String::from(new_norm.as_ref().substr(0u, new_norm.size() - 1u));
    }

    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        ScriptDocument& doc = *m_docs[i];
        if (doc.file_path.empty()) {
            continue;
        }
        const keel::String doc_norm = keel::path_normalize(doc.file_path.as_ref());
        if (!is_dir) {
            if (keel::ascii_equals_ignore_case(doc_norm.as_ref(), old_norm.as_ref()) ||
                sameScriptPath(doc.file_path.as_ref(), new_norm.as_ref())) {
                const keel::String prev_path = doc.file_path.clone();
                doc.file_path = new_norm.clone();
                doc.title = keel::String::from(keel::path_basename(new_norm.as_ref()));
                remapNavHistoryTarget(prev_path.as_ref(), doc.file_path.as_ref());
            }
        } else {
            const keel::StringRef doc_ref = doc_norm.as_ref();
            const keel::StringRef old_ref = old_norm.as_ref();
            if (doc_ref.size() > old_ref.size() &&
                keel::ascii_equals_ignore_case(doc_ref.substr(0u, old_ref.size()), old_ref) &&
                doc_ref[old_ref.size()] == '/') {
                const keel::String prev_path = doc.file_path.clone();
                const keel::StringRef rel_tail = doc_ref.substr(old_ref.size() + 1u);
                keel::String rebound = keel::path_normalize(
                    keel::path_join(new_norm.as_ref(), rel_tail).as_ref()
                );
                if (auto rp = keel::fs_realpath(rebound.as_ref()); rp.is_ok()) {
                    rebound = keel::move(rp.value());
                }
                doc.file_path = keel::move(rebound);
                doc.title = keel::String::from(keel::path_basename(doc.file_path.as_ref()));
                remapNavHistoryTarget(prev_path.as_ref(), doc.file_path.as_ref());
            }
        }
    }

    auto remapClosedEntries = [&](keel::Array<EditorNavLocation>& stack) {
        for (keel::usize i = 0u; i < stack.size(); ++i) {
            if (stack[i].file_or_title.empty()) {
                continue;
            }
            const keel::String entry_norm = keel::path_normalize(stack[i].file_or_title.as_ref());
            if (!is_dir) {
                if (keel::ascii_equals_ignore_case(entry_norm.as_ref(), old_norm.as_ref())) {
                    stack[i].file_or_title = new_norm.clone();
                }
            } else {
                const keel::StringRef entry_ref = entry_norm.as_ref();
                const keel::StringRef old_ref = old_norm.as_ref();
                if (entry_ref.size() > old_ref.size() &&
                    keel::ascii_equals_ignore_case(entry_ref.substr(0u, old_ref.size()), old_ref) &&
                    entry_ref[old_ref.size()] == '/') {
                    const keel::StringRef rel_tail = entry_ref.substr(old_ref.size() + 1u);
                    keel::String rebound = keel::path_normalize(
                        keel::path_join(new_norm.as_ref(), rel_tail).as_ref()
                    );
                    if (auto rp = keel::fs_realpath(rebound.as_ref()); rp.is_ok()) {
                        rebound = keel::move(rp.value());
                    }
                    stack[i].file_or_title = keel::move(rebound);
                }
            }
        }
    };
    remapClosedEntries(m_navBack);
    remapClosedEntries(m_navForward);
    relocateRegistryEntries(old_norm.as_ref(), new_norm.as_ref(), is_dir);
}

void ScriptEditorPanel::notifyPathDeleted(keel::StringRef deleted_path, bool is_dir) {
    if (deleted_path.empty()) {
        return;
    }
    keel::String del_norm = keel::path_normalize(deleted_path);
    while (del_norm.size() > 1u && del_norm.back() == '/') {
        del_norm = keel::String::from(del_norm.as_ref().substr(0u, del_norm.size() - 1u));
    }

    for (keel::usize i = m_docs.size(); i > 0u; --i) {
        const keel::usize idx = i - 1u;
        ScriptDocument& doc = *m_docs[idx];
        if (doc.file_path.empty()) {
            continue;
        }
        const keel::String doc_norm = keel::path_normalize(doc.file_path.as_ref());
        bool matched = false;
        if (!is_dir) {
            matched = keel::ascii_equals_ignore_case(doc_norm.as_ref(), del_norm.as_ref()) ||
                      sameScriptPath(doc.file_path.as_ref(), del_norm.as_ref());
        } else {
            const keel::StringRef doc_ref = doc_norm.as_ref();
            const keel::StringRef del_ref = del_norm.as_ref();
            matched = (doc_ref.size() > del_ref.size() &&
                       keel::ascii_equals_ignore_case(doc_ref.substr(0u, del_ref.size()), del_ref) &&
                       doc_ref[del_ref.size()] == '/');
        }
        if (!matched) {
            continue;
        }
        if (!doc.isDirty()) {
            closeDocument(idx);
        } else {
            doc.saved_revision = keel::Limits<keel::u64>::kMax;
        }
    }
    removeRegistryEntriesMatching(del_norm.as_ref(), is_dir);
}

bool ScriptEditorPanel::openLocation(
    keel::StringRef file_or_title,
    keel::usize line_1based,
    keel::usize col_1based,
    const EngineSession* session,
    bool request_focus
) {
    if (file_or_title.empty()) {
        return false;
    }

    bool activated = false;

    // 1. Direct match against an already-open document's canonical file path
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (!m_docs[i]->file_path.empty() &&
            sameScriptPath(m_docs[i]->file_path.as_ref(), file_or_title)) {
            m_activeTab = keel::as<keel::i32>(i);
            m_activationPending = true;
            activated = true;
            break;
        }
    }

    // 2. Match unsaved / untitled open buffer by title when `file_or_title` is a bare name
    const bool has_dir_sep =
        (file_or_title.find('/') != keel::StringRef::npos) ||
        (file_or_title.find('\\') != keel::StringRef::npos);
    if (!activated && !has_dir_sep) {
        for (keel::usize i = 0u; i < m_docs.size(); ++i) {
            if (m_docs[i]->file_path.empty() &&
                m_docs[i]->title.as_ref() == file_or_title) {
                m_activeTab = keel::as<keel::i32>(i);
                m_activationPending = true;
                activated = true;
                break;
            }
        }
    }

    // 3. Resolve path on disk (direct, relative to last evaluated script dir, or relative to session CWD)
    if (!activated) {
        keel::String resolved;
        const keel::String norm = keel::path_normalize(file_or_title);
        if (keel::fs_is_file(norm.as_ref())) {
            resolved = norm.clone();
        } else if (session != nullptr) {
            const keel::StringRef base_script = !session->lastScriptErrorFile().empty()
                ? session->lastScriptErrorFile()
                : session->lastEvalScriptFile();
            if (!base_script.empty()) {
                const keel::StringRef script_dir = keel::path_dirname(base_script);
                if (!script_dir.empty()) {
                    keel::String cand = keel::path_normalize(keel::path_join(script_dir, file_or_title));
                    if (keel::fs_is_file(cand.as_ref())) {
                        resolved = keel::move(cand);
                    }
                }
            }
            if (resolved.empty() && !session->cwd().empty()) {
                keel::String cand = keel::path_normalize(keel::path_join(session->cwd(), file_or_title));
                if (keel::fs_is_file(cand.as_ref())) {
                    resolved = keel::move(cand);
                }
            }
        }

        if (!resolved.empty()) {
            activated = openFile(resolved.as_ref());
        } else if (!has_dir_sep) {
            // Fallback: bare basename matching an already-open saved tab
            for (keel::usize i = 0u; i < m_docs.size(); ++i) {
                const keel::StringRef doc_base = !m_docs[i]->file_path.empty()
                    ? keel::path_basename(m_docs[i]->file_path.as_ref())
                    : m_docs[i]->title.as_ref();
                if (sameScriptPath(doc_base, file_or_title)) {
                    m_activeTab = keel::as<keel::i32>(i);
                    m_activationPending = true;
                    activated = true;
                    break;
                }
            }
        }
    }

    if (!activated) {
        if (m_ioError.empty()) {
            m_ioError = keel::format("Failed to open '{}'", file_or_title);
        }
        return false;
    }

    m_ioError.clear();

    if (ScriptDocument* doc = activeDocument()) {
        if (line_1based > 0u) {
            doc->controller.NavigateTo(line_1based, col_1based > 0u ? col_1based : 1u);
        }
        if (request_focus) {
            requestDocumentFocus(*doc);
        }
    }
    return true;
}

void ScriptEditorPanel::setActiveIndex(keel::i32 idx) noexcept {
    if (m_docs.empty()) {
        m_activeTab = 0;
        return;
    }
    m_activeTab = keel::clamp(idx, 0, keel::as<keel::i32>(m_docs.size()) - 1);
}

void ScriptEditorPanel::requestDocumentFocus(ScriptDocument& doc) noexcept {
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (m_docs[i]) {
            m_docs[i]->pending_focus = false;
        }
    }
    doc.pending_focus = true;
}

bool ScriptEditorPanel::consumeActivationRequest() noexcept {
    const bool pending = m_activationPending;
    m_activationPending = false;
    return pending;
}

void ScriptEditorPanel::pushNavLocation(keel::Array<EditorNavLocation>& stack, EditorNavLocation loc) {
    if (loc.file_or_title.empty()) {
        return;
    }
    if (!stack.empty()) {
        const EditorNavLocation& top = stack.back();
        if (sameScriptPath(top.file_or_title.as_ref(), loc.file_or_title.as_ref()) &&
            top.line == loc.line &&
            top.col == loc.col) {
            return;
        }
    }
    constexpr keel::usize kMaxNavHistory = 64u;
    if (stack.size() >= kMaxNavHistory) {
        stack.erase(0u);
    }
    stack.push_back(keel::move(loc));
}

void ScriptEditorPanel::remapNavHistoryTarget(keel::StringRef old_id, keel::StringRef new_id) {
    if (old_id.empty() || new_id.empty() || sameScriptPath(old_id, new_id)) {
        return;
    }
    const keel::String old_norm = keel::path_normalize(old_id);
    auto remapStack = [&](keel::Array<EditorNavLocation>& stack) {
        for (keel::usize i = 0u; i < stack.size(); ++i) {
            const keel::String entry_norm = keel::path_normalize(stack[i].file_or_title.as_ref());
            if (sameScriptPath(stack[i].file_or_title.as_ref(), old_id) ||
                keel::ascii_equals_ignore_case(entry_norm.as_ref(), old_norm.as_ref())) {
                stack[i].file_or_title = keel::String::from(new_id);
            }
        }
    };
    remapStack(m_navBack);
    remapStack(m_navForward);
}

keel::i32 ScriptEditorPanel::findFocusedDocumentIndex(const guikit::Context& ui) const noexcept {
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        const ScriptDocument* doc = m_docs[i].get();
        if (doc != nullptr && doc->editor_id.IsValid() && ui.IsFocusWithin(doc->editor_id)) {
            return keel::as<keel::i32>(i);
        }
    }
    return -1;
}

bool ScriptEditorPanel::hasEditorFocus(const guikit::Context& ui) const noexcept {
    return findFocusedDocumentIndex(ui) >= 0;
}

bool ScriptEditorPanel::isEditorHovered(const guikit::Context& ui) const noexcept {
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        const ScriptDocument* doc = m_docs[i].get();
        if (doc == nullptr || !doc->editor_id.IsValid()) {
            continue;
        }
        const guikit::Rect bounds = ui.GetPrevFrameBounds(doc->editor_id);
        if (bounds.w > 0.0f && bounds.h > 0.0f && ui.IsRectHovered(doc->editor_id, bounds)) {
            return true;
        }
    }
    return false;
}

bool ScriptEditorPanel::isAnyDocumentExpanded(const guikit::DockLayout& layout) const noexcept {
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        const ScriptDocument* doc = m_docs[i].get();
        if (doc != nullptr && layout.IsPanelExpanded(doc->dock_id.as_ref())) {
            return true;
        }
    }
    return false;
}

bool ScriptEditorPanel::navigateBack(const EngineSession* session) {
    if (m_navBack.empty()) {
        return false;
    }
    EditorNavLocation cur_loc;
    if (const ScriptDocument* cur = activeDocument()) {
        cur_loc.file_or_title = !cur->file_path.empty() ? cur->file_path.clone() : cur->title.clone();
        cur_loc.line = cur->cursor_line;
        cur_loc.col = cur->cursor_col;
    }
    while (!m_navBack.empty()) {
        const EditorNavLocation target = keel::move(m_navBack.back());
        m_navBack.pop_back();
        if (openLocation(target.file_or_title.as_ref(), target.line, target.col, session, /*request_focus=*/true)) {
            if (!cur_loc.file_or_title.empty()) {
                pushNavLocation(m_navForward, keel::move(cur_loc));
            }
            return true;
        }
        // Clear transient I/O error when skipping over deleted/missing history entries.
        m_ioError.clear();
    }
    return false;
}

bool ScriptEditorPanel::navigateForward(const EngineSession* session) {
    if (m_navForward.empty()) {
        return false;
    }
    EditorNavLocation cur_loc;
    if (const ScriptDocument* cur = activeDocument()) {
        cur_loc.file_or_title = !cur->file_path.empty() ? cur->file_path.clone() : cur->title.clone();
        cur_loc.line = cur->cursor_line;
        cur_loc.col = cur->cursor_col;
    }
    while (!m_navForward.empty()) {
        const EditorNavLocation target = keel::move(m_navForward.back());
        m_navForward.pop_back();
        if (openLocation(target.file_or_title.as_ref(), target.line, target.col, session, /*request_focus=*/true)) {
            if (!cur_loc.file_or_title.empty()) {
                pushNavLocation(m_navBack, keel::move(cur_loc));
            }
            return true;
        }
        m_ioError.clear();
    }
    return false;
}

keel::String ScriptEditorPanel::consumePendingInfoToast() noexcept {
    keel::String out = keel::move(m_pendingInfoToast);
    m_pendingInfoToast.clear();
    return out;
}

void ScriptEditorPanel::requestGoToDefinition(
    ScriptDocument& doc,
    keel::usize trigger_line,
    keel::usize trigger_col,
    keel::StringRef symbol,
    EngineSession& session
) {
    if (!session.isConnected()) {
        return;
    }

    EditorNavLocation origin;
    origin.file_or_title = !doc.file_path.empty() ? doc.file_path.clone() : doc.title.clone();
    origin.line = (trigger_line > 0u) ? trigger_line : doc.cursor_line;
    origin.col = (trigger_col > 0u) ? trigger_col : doc.cursor_col;

    ResolveDefinitionRequest req;
    req.code = doc.text_doc.ToString();
    req.script_file = origin.file_or_title.clone();
    if (!doc.file_path.empty()) {
        req.script_dir = keel::String::from(keel::path_dirname(doc.file_path.as_ref()));
    } else if (!session.cwd().empty()) {
        req.script_dir = keel::String::from(session.cwd());
    }
    req.symbol = keel::String::from(symbol);
    req.line = keel::as<keel::u32>(origin.line);
    req.col = keel::as<keel::u32>(origin.col);

    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        const ScriptDocument* other = m_docs[i].get();
        if (other == nullptr || other == &doc) {
            continue;
        }
        WireOpenBuffer buf;
        buf.file_path = other->file_path.clone();
        buf.title = other->title.clone();
        buf.code = other->text_doc.ToString();
        buf.is_dirty = other->isDirty() || other->file_path.empty();
        req.dirty_buffers.push_back(keel::move(buf));
    }

    keel::String fallback_sym = keel::String::from(symbol);
    m_latestDefReqId = session.resolveDefinition(
        req,
        [this, panel_alive = m_panelAlive, origin = keel::move(origin), fallback_sym = keel::move(fallback_sym), &session](
            keel::u32 req_id,
            ResolveDefinitionResponse resp
        ) mutable {
            if (!*panel_alive || req_id != m_latestDefReqId) {
                return;
            }
            if (resp.kind == DefinitionTargetKind::Location && resp.target_line > 0u) {
                const keel::StringRef dest_id = !resp.target_file.empty()
                    ? resp.target_file.as_ref()
                    : origin.file_or_title.as_ref();
                const keel::usize dest_line = keel::as<keel::usize>(resp.target_line);
                const keel::usize dest_col = (resp.target_col > 0u) ? keel::as<keel::usize>(resp.target_col) : 1u;
                const bool same_loc = sameScriptPath(dest_id, origin.file_or_title.as_ref()) &&
                                      dest_line == origin.line &&
                                      dest_col == origin.col;
                if (!same_loc) {
                    pushNavLocation(m_navBack, keel::move(origin));
                    m_navForward.clear();
                }
                keel::discard(openLocation(dest_id, dest_line, dest_col, &session, /*request_focus=*/true));
            } else {
                const keel::StringRef sym_name = !resp.symbol_display.empty()
                    ? resp.symbol_display.as_ref()
                    : fallback_sym.as_ref();
                if (resp.kind == DefinitionTargetKind::Builtin) {
                    if (!sym_name.empty()) {
                        m_pendingInfoToast = keel::format("'{}' is a built-in function", sym_name);
                    }
                } else if (!sym_name.empty()) {
                    bool is_workspace_var = false;
                    const auto ws = session.workspace();
                    for (keel::usize i = 0u; i < ws.size(); ++i) {
                        if (ws[i].name.as_ref() == sym_name) {
                            is_workspace_var = true;
                            break;
                        }
                    }
                    if (is_workspace_var) {
                        m_pendingInfoToast = keel::format("'{}' is a workspace variable", sym_name);
                    } else {
                        m_pendingInfoToast = keel::format("No definition found for '{}'", sym_name);
                    }
                }
            }
        }
    );
}

void ScriptEditorPanel::closeDocument(keel::usize idx) noexcept {
    if (idx >= m_docs.size()) return;
    const keel::i32 closed_i = keel::as<keel::i32>(idx);
    m_docs.erase(idx);
    if (m_docs.empty()) {
        m_activeTab = 0;
    } else if (closed_i < m_activeTab) {
        --m_activeTab;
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
        const keel::String old_id = !doc.file_path.empty() ? doc.file_path.clone() : doc.title.clone();
        doc.file_path = canonicalScriptPath(res.paths[0u].as_ref());
        doc.title = keel::String::from(keel::path_basename(doc.file_path.as_ref()));
        remapNavHistoryTarget(old_id.as_ref(), doc.file_path.as_ref());
        if (!doc.breakpoints.empty()) {
            recordBreakpointsForFile(doc.file_path.as_ref(), doc.breakpoints.as_ref());
        }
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

void ScriptEditorPanel::saveDocumentAsync(
    guikit::Context& ui,
    keel::usize idx,
    bool force_prompt,
    keel::StringRef default_dir,
    SavedCallback on_saved
) {
    if (idx >= m_docs.size() || !m_docs[idx]) {
        return;
    }
    ScriptDocument& doc = *m_docs[idx];
    if (!force_prompt && !doc.file_path.empty()) {
        const keel::String content = doc.text_doc.ToString();
        const keel::Error err = keel::fs_write_text_atomic(doc.file_path.as_ref(), content.as_ref());
        if (!err.is_ok()) {
            m_ioError = keel::format("Failed to save '{}'", doc.file_path);
            return;
        }
        doc.saved_revision = doc.text_doc.Revision();
        m_ioError.clear();
        guikit::SyncVirtualFilesystem(ui);
        if (on_saved) {
            on_saved();
        }
        return;
    }

    const guikit::FileDialogFilter filters[2] = {
        {.name = "NumKit Scripts", .pattern = "*.m;*.nk"},
        {.name = "All Files", .pattern = "*.*"}
    };
    guikit::FileDialogOptions fopts;
    fopts.kind = guikit::FileDialogKind::SaveFile;
    fopts.title = force_prompt ? "Save NumKit Script As" : "Save NumKit Script";
    fopts.defaultName = doc.title.as_ref();
    if (!doc.file_path.empty()) {
        fopts.defaultPath = keel::path_dirname(doc.file_path.as_ref());
    } else if (!default_dir.empty()) {
        fopts.defaultPath = default_dir;
    }
    fopts.filters = keel::ArrayRef<guikit::FileDialogFilter>(filters, 2u);
    fopts.suggestHostDownload = false;

    keel::Arc<bool> panel_alive = m_panelAlive;
    keel::Arc<bool> doc_alive = doc.alive;
    ScriptEditorPanel* self = this;
    ScriptDocument* doc_ptr = &doc;
    guikit::Context* ui_ptr = &ui;

    guikit::ShowFileDialogAsync(
        ui,
        fopts,
        [panel_alive, doc_alive, self, doc_ptr, ui_ptr, on_saved = keel::move(on_saved)](guikit::FileDialogResult res) mutable {
            if (!*panel_alive || !*doc_alive || !res.accepted || res.paths.empty()) {
                return;
            }
            const keel::String old_id = !doc_ptr->file_path.empty() ? doc_ptr->file_path.clone() : doc_ptr->title.clone();
            doc_ptr->file_path = canonicalScriptPath(res.paths[0u].as_ref());
            doc_ptr->title = keel::String::from(keel::path_basename(doc_ptr->file_path.as_ref()));
            self->remapNavHistoryTarget(old_id.as_ref(), doc_ptr->file_path.as_ref());
            if (!doc_ptr->breakpoints.empty()) {
                self->recordBreakpointsForFile(doc_ptr->file_path.as_ref(), doc_ptr->breakpoints.as_ref());
            }
            const keel::String content = doc_ptr->text_doc.ToString();
            const keel::Error err = keel::fs_write_text_atomic(doc_ptr->file_path.as_ref(), content.as_ref());
            if (!err.is_ok()) {
                self->m_ioError = keel::format("Failed to save '{}'", doc_ptr->file_path);
                return;
            }
            doc_ptr->saved_revision = doc_ptr->text_doc.Revision();
            self->m_ioError.clear();
            guikit::SyncVirtualFilesystem(*ui_ptr);
            if (res.downloadToHost) {
                keel::discard(guikit::DownloadVirtualFileToHost(*ui_ptr, doc_ptr->file_path.as_ref()));
            }
            if (on_saved) {
                on_saved();
            }
            ui_ptr->RequestRepaint(2);
        }
    );
}

void ScriptEditorPanel::saveActiveDocumentAsync(
    guikit::Context& ui,
    keel::StringRef default_dir,
    SavedCallback on_saved
) {
    if (m_activeTab < 0 || keel::as<keel::usize>(m_activeTab) >= m_docs.size()) {
        return;
    }
    saveDocumentAsync(ui, keel::as<keel::usize>(m_activeTab), false, default_dir, keel::move(on_saved));
}

void ScriptEditorPanel::saveActiveDocumentAsAsync(
    guikit::Context& ui,
    keel::StringRef default_dir,
    SavedCallback on_saved
) {
    if (m_activeTab < 0 || keel::as<keel::usize>(m_activeTab) >= m_docs.size()) {
        return;
    }
    saveDocumentAsync(ui, keel::as<keel::usize>(m_activeTab), true, default_dir, keel::move(on_saved));
}

keel::String ScriptEditorPanel::resolvePausedFilePath(const EngineSession& session) {
    if (!session.isDebugPaused()) {
        return {};
    }
    const DebugStateResponse& dbg = session.debugState();
    if (dbg.selected_depth < dbg.frames.size() && !dbg.frames[dbg.selected_depth].file.empty()) {
        return canonicalScriptPath(dbg.frames[dbg.selected_depth].file.as_ref());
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
        return canonicalScriptPath(dbg.script_file.as_ref());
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

void ScriptEditorPanel::recordBreakpointsForFile(
    keel::StringRef file_path,
    keel::ArrayRef<keel::usize> lines
) {
    if (file_path.empty()) {
        return;
    }
    const keel::String norm = canonicalScriptPath(file_path);

    keel::Array<keel::usize> clean;
    clean.reserve(lines.size());
    for (keel::usize i = 0u; i < lines.size(); ++i) {
        if (lines[i] >= 1u && lines[i] <= 65535u) {
            clean.push_back(lines[i]);
        }
    }
    if (!clean.empty()) {
        keel::sort(clean.begin(), clean.end());
        keel::usize write_idx = 1u;
        for (keel::usize i = 1u; i < clean.size(); ++i) {
            if (clean[i] != clean[write_idx - 1u]) {
                clean[write_idx++] = clean[i];
            }
        }
        while (clean.size() > write_idx) {
            clean.pop_back();
        }
    }

    for (keel::usize i = 0u; i < m_breakpointRegistry.size(); ++i) {
        if (sameScriptPath(m_breakpointRegistry[i].file_path.as_ref(), norm.as_ref())) {
            if (clean.empty()) {
                m_breakpointRegistry.erase(i);
                ++m_breakpointRev;
                return;
            }
            bool same = (m_breakpointRegistry[i].lines.size() == clean.size());
            if (same) {
                for (keel::usize k = 0u; k < clean.size(); ++k) {
                    if (m_breakpointRegistry[i].lines[k] != clean[k]) {
                        same = false;
                        break;
                    }
                }
            }
            if (!same) {
                m_breakpointRegistry[i].lines = keel::move(clean);
                ++m_breakpointRev;
            }
            return;
        }
    }

    if (!clean.empty()) {
        m_breakpointRegistry.push_back(BreakpointFileEntry{norm.clone(), keel::move(clean)});
        ++m_breakpointRev;
    }
}

void ScriptEditorPanel::applyRegistryBreakpointsToDoc(ScriptDocument& doc) {
    if (doc.file_path.empty()) {
        return;
    }
    const keel::usize line_count = keel::max<keel::usize>(1u, doc.text_doc.LineCount());
    for (keel::usize i = 0u; i < m_breakpointRegistry.size(); ++i) {
        if (!sameScriptPath(m_breakpointRegistry[i].file_path.as_ref(), doc.file_path.as_ref())) {
            continue;
        }
        for (keel::usize k = 0u; k < m_breakpointRegistry[i].lines.size(); ++k) {
            const keel::usize bp_line = m_breakpointRegistry[i].lines[k];
            if (bp_line < 1u || bp_line > line_count) {
                continue;
            }
            bool exists = false;
            for (keel::usize j = 0u; j < doc.breakpoints.size(); ++j) {
                if (doc.breakpoints[j] == bp_line) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                doc.breakpoints.push_back(bp_line);
            }
        }
        return;
    }
}

void ScriptEditorPanel::removeRegistryEntriesMatching(keel::StringRef deleted_path, bool is_dir) {
    bool changed = false;
    for (keel::usize i = m_breakpointRegistry.size(); i > 0u; --i) {
        const keel::usize idx = i - 1u;
        const keel::String entry_norm = keel::path_normalize(m_breakpointRegistry[idx].file_path.as_ref());
        bool matched = false;
        if (!is_dir) {
            matched = keel::ascii_equals_ignore_case(entry_norm.as_ref(), deleted_path) ||
                      sameScriptPath(m_breakpointRegistry[idx].file_path.as_ref(), deleted_path);
        } else {
            const keel::StringRef entry_ref = entry_norm.as_ref();
            matched = (entry_ref.size() > deleted_path.size() &&
                       keel::ascii_equals_ignore_case(entry_ref.substr(0u, deleted_path.size()), deleted_path) &&
                       entry_ref[deleted_path.size()] == '/');
        }
        if (matched) {
            m_breakpointRegistry.erase(idx);
            changed = true;
        }
    }
    if (changed) {
        ++m_breakpointRev;
    }
}

void ScriptEditorPanel::relocateRegistryEntries(
    keel::StringRef old_norm,
    keel::StringRef new_norm,
    bool is_dir
) {
    bool changed = false;
    for (keel::usize i = 0u; i < m_breakpointRegistry.size(); ++i) {
        const keel::String entry_norm = keel::path_normalize(m_breakpointRegistry[i].file_path.as_ref());
        if (!is_dir) {
            if (keel::ascii_equals_ignore_case(entry_norm.as_ref(), old_norm)) {
                m_breakpointRegistry[i].file_path = keel::String::from(new_norm);
                changed = true;
            }
        } else {
            const keel::StringRef entry_ref = entry_norm.as_ref();
            if (entry_ref.size() > old_norm.size() &&
                keel::ascii_equals_ignore_case(entry_ref.substr(0u, old_norm.size()), old_norm) &&
                entry_ref[old_norm.size()] == '/') {
                const keel::StringRef rel_tail = entry_ref.substr(old_norm.size() + 1u);
                const keel::String rebound = canonicalScriptPath(
                    keel::path_join(new_norm, rel_tail).as_ref()
                );
                m_breakpointRegistry[i].file_path = rebound.clone();
                changed = true;
            }
        }
    }
    if (changed) {
        ++m_breakpointRev;
    }
}

bool ScriptEditorPanel::hasAnyBreakpoints() const noexcept {
    if (!m_breakpointRegistry.empty()) {
        return true;
    }
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (m_docs[i] && !m_docs[i]->breakpoints.empty()) {
            return true;
        }
    }
    return false;
}

keel::Array<WireBreakpoint> ScriptEditorPanel::collectAllWireBreakpoints() const {
    keel::Array<WireBreakpoint> out;
    for (keel::usize i = 0u; i < m_breakpointRegistry.size(); ++i) {
        const BreakpointFileEntry& entry = m_breakpointRegistry[i];
        for (keel::usize k = 0u; k < entry.lines.size(); ++k) {
            if (entry.lines[k] >= 1u && entry.lines[k] <= 65535u) {
                out.push_back(WireBreakpoint{
                    entry.file_path.clone(),
                    keel::as<keel::u16>(entry.lines[k]),
                    {}
                });
            }
        }
    }
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (!m_docs[i] || !m_docs[i]->file_path.empty()) {
            continue;
        }
        const ScriptDocument& doc = *m_docs[i];
        for (keel::usize k = 0u; k < doc.breakpoints.size(); ++k) {
            if (doc.breakpoints[k] >= 1u && doc.breakpoints[k] <= 65535u) {
                out.push_back(WireBreakpoint{
                    doc.title.clone(),
                    keel::as<keel::u16>(doc.breakpoints[k]),
                    {}
                });
            }
        }
    }
    return out;
}

keel::Array<IdeSavedBreakpointFile> ScriptEditorPanel::exportSavedBreakpoints() const {
    keel::Array<IdeSavedBreakpointFile> out;
    out.reserve(m_breakpointRegistry.size());
    for (keel::usize i = 0u; i < m_breakpointRegistry.size(); ++i) {
        const BreakpointFileEntry& entry = m_breakpointRegistry[i];
        if (entry.file_path.empty() || entry.lines.empty()) {
            continue;
        }
        IdeSavedBreakpointFile bf;
        bf.path = canonicalScriptPath(entry.file_path.as_ref());
        bf.lines.reserve(entry.lines.size());
        for (keel::usize k = 0u; k < entry.lines.size(); ++k) {
            if (entry.lines[k] >= 1u && entry.lines[k] <= 65535u) {
                bf.lines.push_back(keel::as<keel::u32>(entry.lines[k]));
            }
        }
        if (!bf.lines.empty()) {
            out.push_back(keel::move(bf));
        }
    }
    return out;
}

void ScriptEditorPanel::importSavedBreakpoints(keel::ArrayRef<IdeSavedBreakpointFile> saved) {
    for (keel::usize i = 0u; i < saved.size(); ++i) {
        if (saved[i].path.empty() || saved[i].lines.empty()) {
            continue;
        }
        keel::Array<keel::usize> lines;
        lines.reserve(saved[i].lines.size());
        for (keel::usize k = 0u; k < saved[i].lines.size(); ++k) {
            if (saved[i].lines[k] >= 1u && saved[i].lines[k] <= 65535u) {
                lines.push_back(keel::as<keel::usize>(saved[i].lines[k]));
            }
        }
        recordBreakpointsForFile(saved[i].path.as_ref(), lines.as_ref());
    }
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (m_docs[i]) {
            applyRegistryBreakpointsToDoc(*m_docs[i]);
        }
    }
}

void ScriptEditorPanel::syncBreakpointsIfNeeded(EngineSession& session) {
    if (!session.isConnected()) {
        m_wasSessionConnected = false;
        return;
    }
    const bool just_connected = !m_wasSessionConnected;
    m_wasSessionConnected = true;
    if (!just_connected && m_breakpointRev == m_lastSyncedBpRev && m_stopOnError == m_lastSyncedStopOnError) {
        return;
    }
    const auto all_bps = collectAllWireBreakpoints();
    if (session.syncBreakpoints(all_bps.as_ref(), m_stopOnError)) {
        m_lastSyncedBpRev = m_breakpointRev;
        m_lastSyncedStopOnError = m_stopOnError;
    }
}

void ScriptEditorPanel::dispatchDebugAction(EngineSession& session, WireDebugAction action) {
    if (ScriptDocument* doc = activeDocument()) {
        dispatchDebugActionForDoc(session, *doc, action);
        return;
    }
    DebugStepRequest sreq;
    sreq.action = action;
    sreq.file_breakpoints = collectAllWireBreakpoints();
    sreq.stop_on_error = m_stopOnError;
    keel::discard(session.debugStep(sreq));
}

void ScriptEditorPanel::dispatchDebugActionForDoc(
    EngineSession& session,
    ScriptDocument& doc,
    WireDebugAction action
) {
    if (!doc.file_path.empty()) {
        recordBreakpointsForFile(doc.file_path.as_ref(), doc.breakpoints.as_ref());
    }
    DebugStepRequest sreq;
    sreq.action = action;
    sreq.file_breakpoints = collectAllWireBreakpoints();
    sreq.stop_on_error = m_stopOnError;
    keel::discard(session.debugStep(sreq));
}

void ScriptEditorPanel::syncWorkingDirectoryForScriptRun(
    EngineSession& session,
    const ScriptDocument& doc
) const {
    if (!m_changeFolderOnRun || doc.file_path.empty() || !session.isConnected()) {
        return;
    }
    const keel::String target_dir = EngineSession::resolveScriptRunDirectory(doc.file_path.as_ref());
    if (target_dir.empty() || !keel::fs_is_dir(target_dir.as_ref())) {
        return;
    }
    if (!sameScriptPath(session.cwd(), target_dir.as_ref())) {
        keel::discard(session.setCwd(target_dir.as_ref()));
    }
}

void ScriptEditorPanel::runScriptForDoc(
    EngineSession& session,
    ScriptDocument& doc,
    bool force_debug_step
) {
    if (!session.isConnected()) return;

    syncWorkingDirectoryForScriptRun(session, doc);

    const keel::String code = doc.text_doc.ToString();
    const keel::StringRef fpath = doc.file_path.as_ref();
    const keel::StringRef fdir = fpath.empty() ? session.cwd() : keel::path_dirname(fpath);

    if (!doc.file_path.empty()) {
        recordBreakpointsForFile(doc.file_path.as_ref(), doc.breakpoints.as_ref());
    }
    const bool use_debugger = force_debug_step || hasAnyBreakpoints() || m_stopOnError;
    if (use_debugger) {
        DebugStartRequest dreq;
        dreq.code = code.clone();
        dreq.script_dir = keel::String::from(fdir);
        dreq.script_file = fpath.empty() ? doc.title.clone() : keel::String::from(fpath);
        dreq.file_breakpoints = collectAllWireBreakpoints();
        dreq.stop_on_error = m_stopOnError;
        dreq.step_first_line = force_debug_step;
        keel::discard(session.debugStart(dreq));
    } else {
        keel::discard(session.eval(
            code.as_ref(),
            false,
            fdir,
            fpath.empty() ? doc.title.as_ref() : fpath
        ));
    }
}

void ScriptEditorPanel::runActiveScript(EngineSession& session, bool force_debug_step) {
    ScriptDocument* doc = activeDocument();
    if (!doc || !session.isConnected()) return;
    runScriptForDoc(session, *doc, force_debug_step);
}

void ScriptEditorPanel::runSectionForDoc(EngineSession& session, ScriptDocument& doc) {
    if (!session.isConnected()) return;

    const keel::usize n_lines = doc.text_doc.LineCount();
    if (n_lines == 0u) return;

    const keel::usize cur0 = (doc.cursor_line > 0u)
        ? keel::min(doc.cursor_line - 1u, n_lines - 1u)
        : 0u;

    keel::usize start_line = 0u;
    for (keel::usize l = cur0 + 1u; l > 0u; --l) {
        if (isSectionHeaderLine(doc.text_doc, l - 1u)) {
            start_line = l - 1u;
            break;
        }
    }

    keel::usize end_line = n_lines - 1u;
    for (keel::usize l = cur0 + 1u; l < n_lines; ++l) {
        if (isSectionHeaderLine(doc.text_doc, l)) {
            end_line = l - 1u;
            break;
        }
    }

    const guikit::TextLineRange r0 = doc.text_doc.LineByteRange(start_line);
    const guikit::TextLineRange r1 = doc.text_doc.LineByteRange(end_line);
    const keel::usize byte_start = r0.startByte;
    const keel::usize byte_end = r1.startByte + r1.totalBytes;
    if (byte_end <= byte_start) return;

    keel::String snippet;
    doc.text_doc.ReadSlice(byte_start, byte_end - byte_start, snippet);

    syncWorkingDirectoryForScriptRun(session, doc);

    const keel::String full_code = doc.text_doc.ToString();
    const keel::u32 first_line = keel::as<keel::u32>(start_line + 1u);
    const keel::StringRef fpath = doc.file_path.as_ref();
    const keel::StringRef fdir = fpath.empty() ? session.cwd() : keel::path_dirname(fpath);
    const keel::StringRef doc_file = fpath.empty() ? doc.title.as_ref() : fpath;

    if (!doc.file_path.empty()) {
        recordBreakpointsForFile(doc.file_path.as_ref(), doc.breakpoints.as_ref());
    }
    if (hasAnyBreakpoints() || m_stopOnError) {
        DebugStartRequest dreq;
        dreq.code = snippet.clone();
        dreq.first_line = first_line;
        dreq.context_code = full_code.clone();
        dreq.display_command = snippet.clone();
        dreq.script_dir = keel::String::from(fdir);
        dreq.script_file = keel::String::from(doc_file);
        dreq.file_breakpoints = collectAllWireBreakpoints();
        dreq.stop_on_error = m_stopOnError;
        keel::discard(session.debugStart(dreq));
    } else {
        keel::discard(session.evalSection(
            snippet.as_ref(),
            first_line,
            full_code.as_ref(),
            fdir,
            doc_file,
            snippet.as_ref()
        ));
    }
}

void ScriptEditorPanel::runActiveSection(EngineSession& session) {
    ScriptDocument* doc = activeDocument();
    if (!doc || !session.isConnected()) return;
    runSectionForDoc(session, *doc);
}

void ScriptEditorPanel::setEditorZoom(keel::f32 zoom_factor) noexcept {
    syncEditorZoom(zoom_factor, nullptr);
}

void ScriptEditorPanel::syncEditorZoom(keel::f32 zoom_factor, const ScriptDocument* source_doc) noexcept {
    m_editorZoom = keel::clamp(
        zoom_factor,
        guikit::CodeEditorController::kMinZoom,
        guikit::CodeEditorController::kMaxZoom
    );
    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
        if (m_docs[i].get() != source_doc) {
            m_docs[i]->controller.SetZoom(m_editorZoom);
        }
    }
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

        const keel::StringRef doc_id = doc.file_path.empty() ? doc.title.as_ref() : doc.file_path.as_ref();
        const bool is_nk_doc = isNkScriptName(doc_id);

        // ── 1. Debounced Syntax Check Scheduling ────────────────────────────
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
                },
                doc_id
            );
            if (req_id == 0u) {
                doc.syntax_check_pending = false;
            }
        }

        // ── 4. Assemble CodeDiagnostics & Hover Debug Vars ──────────────────
        m_diagCodeOwners.clear();
        m_diagMsgOwners.clear();
        keel::Array<guikit::CodeDiagnostic> gui_diags;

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
        const bool paused_in_doc = paused && (paused_file.empty() || sameScriptPath(paused_file.as_ref(), doc_id));
        const keel::usize paused_line = paused_in_doc ? resolvePausedLine(session) : 0u;

        if (paused_in_doc && dbg.at_error_pause && !dbg.error_msg.empty()) {
            m_diagMsgOwners.push_back(dbg.error_msg.clone());
            gui_diags.push_back(guikit::CodeDiagnostic{
                .line = keel::max<keel::usize>(1u, paused_line),
                .severity = guikit::DiagnosticSeverity::Error,
                .message = m_diagMsgOwners.back().as_ref(),
                .code = "runtime"
            });
        } else if (session.scriptErrorSeq() > 0u &&
                   !session.lastScriptErrorResponse().ok &&
                   !session.lastScriptErrorResponse().cancelled) {
            const keel::u64 err_seq = session.scriptErrorSeq();
            if (doc.seen_script_error_seq != err_seq) {
                doc.seen_script_error_seq = err_seq;
                doc.script_error_doc_revision = cur_rev;
            }
            // Automatically dismiss stale runtime error marker as soon as the user edits this document
            if (cur_rev == doc.script_error_doc_revision) {
                const EvalResponse& er = session.lastScriptErrorResponse();
                bool emitted_any_frame = false;

                for (keel::usize si = 0u; si < er.error_stack.size(); ++si) {
                    const WireStackFrame& fr = er.error_stack[si];
                    if (fr.line == 0u || !sameScriptPath(fr.file.as_ref(), doc_id)) {
                        continue;
                    }
                    const keel::usize matched_line = keel::as<keel::usize>(fr.line);
                    const bool has_col = (fr.col > 0u);
                    const keel::u32 matched_col = has_col ? (fr.col - 1u) : 0u;
                    bool token_already_marked = false;
                    for (keel::usize di = 0u; di < gui_diags.size(); ++di) {
                        if (gui_diags[di].line == matched_line &&
                            gui_diags[di].hasColumn == has_col &&
                            (!has_col || gui_diags[di].startCol == matched_col)) {
                            token_already_marked = true;
                            break;
                        }
                    }
                    if (token_already_marked) {
                        continue;
                    }

                    if (si == 0u) {
                        m_diagCodeOwners.push_back(er.error_id.clone());
                        m_diagMsgOwners.push_back(er.error_msg.clone());
                        gui_diags.push_back(has_col
                            ? guikit::CodeDiagnostic::AtToken(
                                matched_line,
                                matched_col,
                                guikit::DiagnosticSeverity::Error,
                                m_diagMsgOwners.back().as_ref(),
                                m_diagCodeOwners.back().as_ref()
                            )
                            : guikit::CodeDiagnostic::WholeLine(
                                matched_line,
                                guikit::DiagnosticSeverity::Error,
                                m_diagMsgOwners.back().as_ref(),
                                m_diagCodeOwners.back().as_ref()
                            )
                        );
                    } else {
                        m_diagCodeOwners.push_back(keel::String::from("CallSite"));
                        const keel::StringRef inner_target = !er.error_stack[0u].file.empty()
                            ? keel::path_basename(er.error_stack[0u].file.as_ref())
                            : er.error_stack[0u].function_name.as_ref();
                        if (!inner_target.empty() && er.error_stack[0u].line > 0u) {
                            m_diagMsgOwners.push_back(keel::format(
                                "Call site -> {}:{}: {}",
                                inner_target,
                                er.error_stack[0u].line,
                                er.error_msg
                            ));
                        } else {
                            m_diagMsgOwners.push_back(er.error_msg.clone());
                        }
                        gui_diags.push_back(has_col
                            ? guikit::CodeDiagnostic::AtToken(
                                matched_line,
                                matched_col,
                                guikit::DiagnosticSeverity::CallSite,
                                m_diagMsgOwners.back().as_ref(),
                                m_diagCodeOwners.back().as_ref()
                            )
                            : guikit::CodeDiagnostic::WholeLine(
                                matched_line,
                                guikit::DiagnosticSeverity::CallSite,
                                m_diagMsgOwners.back().as_ref(),
                                m_diagCodeOwners.back().as_ref()
                            )
                        );
                    }
                    emitted_any_frame = true;
                }

                if (!emitted_any_frame && er.error_line > 0) {
                    const keel::StringRef fallback_file = !er.error_file.empty()
                        ? er.error_file.as_ref()
                        : session.lastScriptErrorFile();
                    if (sameScriptPath(fallback_file, doc_id)) {
                        const keel::usize matched_line = keel::as<keel::usize>(er.error_line);
                        const bool has_col = (er.error_col > 0);
                        const keel::u32 matched_col = has_col ? keel::as<keel::u32>(er.error_col - 1) : 0u;
                        m_diagCodeOwners.push_back(er.error_id.clone());
                        m_diagMsgOwners.push_back(er.error_msg.clone());
                        gui_diags.push_back(has_col
                            ? guikit::CodeDiagnostic::AtToken(
                                matched_line,
                                matched_col,
                                guikit::DiagnosticSeverity::Error,
                                m_diagMsgOwners.back().as_ref(),
                                m_diagCodeOwners.back().as_ref()
                            )
                            : guikit::CodeDiagnostic::WholeLine(
                                matched_line,
                                guikit::DiagnosticSeverity::Error,
                                m_diagMsgOwners.back().as_ref(),
                                m_diagCodeOwners.back().as_ref()
                            )
                        );
                    }
                }
            }
        }

        // ── 3. Disk I/O Error Banner (shown strictly on file save/open failure) ─
        if (!m_ioError.empty()) {
            if (auto err_row = guikit::Row(ui, {
                .gap = 6.0f,
                .padding = guikit::Padding::Symmetric(4.0f, 2.0f),
                .align = guikit::Alignment::Center
            })) {
                guikit::Tag(ui, m_ioError.as_ref(), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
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
        ed_opts.placeholder = is_nk_doc
            ? "// Write NumKit (.nk) code here..."
            : "% Write NumKit (.m) code here...";
        ed_opts.showLineNumbers = true;
        ed_opts.wordWrap = false;
        ed_opts.syntax = is_nk_doc ? makeNkSyntaxConfig() : guikit::SyntaxConfig::Matlab();
        ed_opts.showMinimap = (m_scrollbarMode == guikit::EditorScrollbarMode::Minimap);
        ed_opts.scrollbarMode = m_scrollbarMode;
        ed_opts.showStatusBar = true;
        ed_opts.showIndentGuides = true;
        ed_opts.codeFolding = true;
        ed_opts.enableSearch = true;
        ed_opts.enableGoToDefinition = true;
        ed_opts.highlightOccurrences = true;
        ed_opts.matchBrackets = true;
        ed_opts.enableBreakpoints = true;
        ed_opts.breakpointPlacement = guikit::BreakpointPlacement::AfterLineNumbers;
        ed_opts.breakpoints = doc.breakpoints;
        ed_opts.executionLine = exec_line;
        ed_opts.showDebugToolbar = paused_in_doc;
        ed_opts.diagnostics = gui_diags.as_ref();
        ed_opts.debugVariables = dbg_vars.as_ref();
        ed_opts.controller = &doc.controller;
        ed_opts.zoom = m_editorZoom;
        ed_opts.size = guikit::UiSize::Sm;
        ed_opts.width = guikit::SizeMode::Stretch;
        ed_opts.height = guikit::SizeMode::Stretch;

        if (doc.pending_focus) {
            doc.pending_focus = false;
            doc.controller.RequestFocus();
        }
        keel::Array<keel::usize> bps_before;
        bps_before.reserve(doc.breakpoints.size());
        for (keel::usize bi = 0u; bi < doc.breakpoints.size(); ++bi) {
            bps_before.push_back(doc.breakpoints[bi]);
        }
        const guikit::CodeEditorResponse ed_res = guikit::CodeEditor(ui, doc.text_doc, ed_opts);
        bool bps_changed = (bps_before.size() != doc.breakpoints.size());
        if (!bps_changed) {
            for (keel::usize bi = 0u; bi < bps_before.size(); ++bi) {
                if (bps_before[bi] != doc.breakpoints[bi]) {
                    bps_changed = true;
                    break;
                }
            }
        }
        if (bps_changed) {
            if (!doc.file_path.empty()) {
                recordBreakpointsForFile(doc.file_path.as_ref(), doc.breakpoints.as_ref());
            } else {
                ++m_breakpointRev;
            }
            syncBreakpointsIfNeeded(session);
        }
        doc.editor_id = ed_res.id;
        doc.cursor_line = ed_res.cursorLine;
        doc.cursor_col = ed_res.cursorColumn;
        const bool doc_has_focus = ed_res.focused || (doc.editor_id.IsValid() && ui.IsFocusWithin(doc.editor_id));
        const bool gained_focus = doc_has_focus && !doc.was_focused;
        doc.was_focused = doc_has_focus;
        if (gained_focus) {
            for (keel::usize i = 0u; i < m_docs.size(); ++i) {
                if (m_docs[i]) {
                    m_docs[i]->pending_focus = false;
                }
            }
            for (keel::usize i = 0u; i < m_docs.size(); ++i) {
                if (m_docs[i].get() == &doc) {
                    if (m_activeTab != keel::as<keel::i32>(i)) {
                        m_activeTab = keel::as<keel::i32>(i);
                        ui.RequestRepaint(2);
                    }
                    m_activationPending = true;
                    break;
                }
            }
        }
        if (ed_res.definitionRequested && session.isConnected()) {
            requestGoToDefinition(
                doc,
                ed_res.definitionLine,
                ed_res.definitionColumn,
                ed_res.definitionSymbol,
                session
            );
        }
        if (keel::abs(ed_res.zoom - m_editorZoom) > 0.0005f) {
            syncEditorZoom(ed_res.zoom, &doc);
            ui.RequestRepaint(2);
        }

        if (ed_res.focused) {
            keel::discard(window);
            if (ui.ConsumeAction(guikit::KeyAction::SaveAs)) {
                for (keel::usize i = 0u; i < m_docs.size(); ++i) {
                    if (m_docs[i].get() == &doc) {
                        saveDocumentAsync(ui, i, true, session.cwd(), keel::move(on_saved));
                        break;
                    }
                }
            } else if (ui.ConsumeAction(guikit::KeyAction::Save)) {
                for (keel::usize i = 0u; i < m_docs.size(); ++i) {
                    if (m_docs[i].get() == &doc) {
                        saveDocumentAsync(ui, i, false, session.cwd(), keel::move(on_saved));
                        break;
                    }
                }
            } else if (ui.ConsumeShortcut(guikit::KeyChord::Primary(guikit::Key::Enter)) &&
                       session.isConnected() && !session.isBusy() && !paused) {
                runSectionForDoc(session, doc);
            }
        }

        switch (ed_res.debugAction) {
            case guikit::CodeDebugAction::Continue:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::Continue);
                else runScriptForDoc(session, doc, false);
                break;
            case guikit::CodeDebugAction::StepOver:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::StepOver);
                else runScriptForDoc(session, doc, true);
                break;
            case guikit::CodeDebugAction::StepInto:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::StepInto);
                else runScriptForDoc(session, doc, true);
                break;
            case guikit::CodeDebugAction::StepOut:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::StepOut);
                break;
            case guikit::CodeDebugAction::Stop:
                if (paused) dispatchDebugActionForDoc(session, doc, WireDebugAction::Stop);
                else session.cancelEval();
                break;
            case guikit::CodeDebugAction::Restart: {
                ScriptDocument* target_doc = &doc;
                if (paused && !session.debugState().script_file.empty()) {
                    const keel::StringRef entry_file = session.debugState().script_file.as_ref();
                    for (keel::usize i = 0u; i < m_docs.size(); ++i) {
                        if (m_docs[i] && (sameScriptPath(m_docs[i]->file_path.as_ref(), entry_file)
                                          || m_docs[i]->title.as_ref() == entry_file)) {
                            target_doc = m_docs[i].get();
                            break;
                        }
                    }
                }
                runScriptForDoc(session, *target_doc, true);
                break;
            }
            case guikit::CodeDebugAction::ToggleBreakpoint:
            case guikit::CodeDebugAction::None:
            default:
                break;
        }
    }
}

} // namespace numkit::ide
