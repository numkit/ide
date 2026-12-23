#pragma once

#include <guikit/context.hpp>
#include <guikit/app/main_window.hpp>
#include <guikit/surfaces/dock_area.hpp>
#include <guikit/text/text_document.hpp>
#include <guikit/fields/text_area.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/ide_session_state.hpp>

namespace numkit::ide {

/// One open script document tab in the IDE code editor.
struct ScriptDocument {
    ScriptDocument() = default;
    ~ScriptDocument() noexcept {
        if (alive) {
            *alive = false;
        }
    }

    ScriptDocument(const ScriptDocument&) = delete;
    ScriptDocument& operator=(const ScriptDocument&) = delete;

    keel::Arc<bool> alive{keel::make_arc<bool>(true)};
    keel::String dock_id{};
    keel::String file_path{};
    keel::String title{};
    guikit::TextDocument text_doc{};
    guikit::CodeEditorController controller{};

    keel::u64 saved_revision = 0u;
    keel::u64 last_edit_revision = 0u;
    keel::u64 syntax_checked_revision = 0u;
    keel::u64 seen_script_error_seq = 0u;
    keel::u64 script_error_doc_revision = 0u;
    bool syntax_check_pending = false;
    keel::f64 last_edit_sec = 0.0;
    keel::usize cursor_line = 1u;
    keel::usize cursor_col = 1u;
    guikit::Id editor_id{};
    bool was_focused = false;
    bool pending_focus = false;

    keel::Array<keel::usize> breakpoints{};
    keel::Array<WireDiagnostic> diagnostics{};

    [[nodiscard]] bool isDirty() const noexcept {
        return text_doc.Revision() != saved_revision;
    }
};

/// Multi-tab MATLAB script editor with live IPC diagnostics and breakpoints.
class ScriptEditorPanel {
public:
    using SavedCallback = keel::Function<void()>;

    ScriptEditorPanel();
    ~ScriptEditorPanel() noexcept;

    /// Creates a new untitled script tab (optionally seeded with `initial_code`).
    void newUntitled(keel::StringRef initial_code = {});

    /// Opens an existing `.m` / text file (or focuses it if already open). Returns true on success.
    bool openFile(keel::StringRef path);

    /// Restores a list of saved disk-backed tabs (replacing the initial `Untitled1.m` boilerplate if at least one file opens).
    bool restoreSavedFiles(keel::ArrayRef<IdeSavedOpenFile> saved_files, keel::StringRef active_file = {});

    /// Opens or activates `file_or_title` in its editor tab, moves the caret to 1-based `(line, col)`, unfolds any containing block, scrolls it into view, and requests editor focus.
    bool openLocation(
        keel::StringRef file_or_title,
        keel::usize line_1based = 0u,
        keel::usize col_1based = 1u,
        const EngineSession* session = nullptr,
        bool request_focus = true
    );

    /// Closes the tab at `idx`.
    void closeDocument(keel::usize idx) noexcept;

    /// Seamlessly rebinds open document tabs whose file (or parent folder) was renamed or moved on disk.
    void notifyPathRelocated(keel::StringRef old_path, keel::StringRef new_path, bool is_dir);

    /// Closes clean open tabs matching a deleted file/folder; keeps dirty tabs open and marked unsaved.
    void notifyPathDeleted(keel::StringRef deleted_path, bool is_dir);

    /// Saves active (or indexed) document to disk; prompts via native file dialog if untitled and `window != nullptr`.
    bool saveDocument(keel::usize idx, guikit::MainWindow* window = nullptr, SavedCallback on_saved = {});
    bool saveActiveDocument(guikit::MainWindow* window = nullptr, SavedCallback on_saved = {});

    /// Prompts for a destination path and saves active (or indexed) document under that new file name.
    bool saveDocumentAs(keel::usize idx, guikit::MainWindow* window = nullptr, SavedCallback on_saved = {});
    bool saveActiveDocumentAs(guikit::MainWindow* window = nullptr, SavedCallback on_saved = {});

    /// Async-friendly save using `guikit::ShowFileDialogAsync` (native dialog on desktop, virtual `FilePickerModal` on Web).
    void saveDocumentAsync(
        guikit::Context& ui,
        keel::usize idx,
        bool force_prompt,
        keel::StringRef default_dir,
        SavedCallback on_saved = {}
    );
    void saveActiveDocumentAsync(
        guikit::Context& ui,
        keel::StringRef default_dir,
        SavedCallback on_saved = {}
    );
    void saveActiveDocumentAsAsync(
        guikit::Context& ui,
        keel::StringRef default_dir,
        SavedCallback on_saved = {}
    );

    /// Resolves the normalized file path (or untitled tab title) corresponding to the active paused debugger frame.
    [[nodiscard]] static keel::String resolvePausedFilePath(const EngineSession& session);

    /// Resolves the 1-based execution line for the active paused debugger frame (0 if not paused).
    [[nodiscard]] static keel::usize resolvePausedLine(const EngineSession& session) noexcept;

    /// Runs the active script (debugging if breakpoints exist, `stopOnError` is enabled, or `force_debug_step` is true).
    void runActiveScript(EngineSession& session, bool force_debug_step = false);

    /// Runs only the `%%` section containing the active cursor line.
    void runActiveSection(EngineSession& session);

    /// Dispatches a debugger step/continue/stop action with session-wide breakpoints.
    void dispatchDebugAction(EngineSession& session, WireDebugAction action);

    /// Returns true if any breakpoint exists across open tabs or the closed-tab registry.
    [[nodiscard]] bool hasAnyBreakpoints() const noexcept;

    /// Collects all file-scoped breakpoints across the session registry and open untitled tabs.
    [[nodiscard]] keel::Array<WireBreakpoint> collectAllWireBreakpoints() const;

    /// Exports persisted disk-backed breakpoint entries for `IdeSessionState`.
    [[nodiscard]] keel::Array<IdeSavedBreakpointFile> exportSavedBreakpoints() const;

    /// Imports persisted disk-backed breakpoint entries from `IdeSessionState` and applies them to open tabs.
    void importSavedBreakpoints(keel::ArrayRef<IdeSavedBreakpointFile> saved);

    /// Pushes `SyncBreakpointsReq` whenever breakpoints, `stopOnError`, or connection state change.
    void syncBreakpointsIfNeeded(EngineSession& session);

    /// Resolves symbol at `(trigger_line, trigger_col)` asynchronously via the engine worker AST resolver and jumps to definition (or queues built-in toast).
    void requestGoToDefinition(
        ScriptDocument& doc,
        keel::usize trigger_line,
        keel::usize trigger_col,
        keel::StringRef symbol,
        EngineSession& session
    );

    [[nodiscard]] bool canNavigateBack() const noexcept { return !m_navBack.empty(); }
    [[nodiscard]] bool canNavigateForward() const noexcept { return !m_navForward.empty(); }
    [[nodiscard]] bool hasEditorFocus(const guikit::Context& ui) const noexcept;
    [[nodiscard]] keel::i32 findFocusedDocumentIndex(const guikit::Context& ui) const noexcept;
    [[nodiscard]] bool isEditorHovered(const guikit::Context& ui) const noexcept;
    [[nodiscard]] bool isAnyDocumentExpanded(const guikit::DockLayout& layout) const noexcept;
    bool navigateBack(const EngineSession* session = nullptr);
    bool navigateForward(const EngineSession* session = nullptr);
    [[nodiscard]] keel::String consumePendingInfoToast() noexcept;

    /// Renders a single script document body (diagnostics banner and CodeEditor) inside its DockArea tab.
    void renderDocument(
        guikit::Context& ui,
        ScriptDocument& doc,
        EngineSession& session,
        guikit::MainWindow* window = nullptr,
        SavedCallback on_saved = {}
    );

    [[nodiscard]] keel::ArrayRef<keel::Arc<ScriptDocument>> documents() const noexcept { return m_docs; }
    [[nodiscard]] keel::usize documentCount() const noexcept { return m_docs.size(); }
    [[nodiscard]] keel::i32 activeIndex() const noexcept { return m_activeTab; }
    void setActiveIndex(keel::i32 idx) noexcept;
    void requestDocumentFocus(ScriptDocument& doc) noexcept;
    [[nodiscard]] bool hasPendingActivation() const noexcept { return m_activationPending; }
    [[nodiscard]] bool consumeActivationRequest() noexcept;
    [[nodiscard]] ScriptDocument* activeDocument() noexcept;
    [[nodiscard]] const ScriptDocument* activeDocument() const noexcept;

    [[nodiscard]] bool stopOnError() const noexcept { return m_stopOnError; }
    [[nodiscard]] bool& stopOnErrorRef() noexcept { return m_stopOnError; }
    void setStopOnError(bool enabled) noexcept { m_stopOnError = enabled; }
    [[nodiscard]] bool changeFolderOnRun() const noexcept { return m_changeFolderOnRun; }
    [[nodiscard]] bool& changeFolderOnRunRef() noexcept { return m_changeFolderOnRun; }
    void setChangeFolderOnRun(bool enabled) noexcept { m_changeFolderOnRun = enabled; }
    [[nodiscard]] keel::f32 editorZoom() const noexcept { return m_editorZoom; }
    void setEditorZoom(keel::f32 zoom_factor) noexcept;
    [[nodiscard]] guikit::EditorScrollbarMode scrollbarMode() const noexcept { return m_scrollbarMode; }
    void setScrollbarMode(guikit::EditorScrollbarMode mode) noexcept { m_scrollbarMode = mode; }
    [[nodiscard]] keel::StringRef lastError() const noexcept { return m_ioError.as_ref(); }

private:
    struct EditorNavLocation {
        keel::String file_or_title{};
        keel::usize line = 1u;
        keel::usize col = 1u;
    };

    void pushNavLocation(keel::Array<EditorNavLocation>& stack, EditorNavLocation loc);
    void remapNavHistoryTarget(keel::StringRef old_id, keel::StringRef new_id);
    void syncEditorZoom(keel::f32 zoom_factor, const ScriptDocument* source_doc) noexcept;
    bool saveDocumentImpl(keel::usize idx, bool force_prompt, guikit::MainWindow* window, SavedCallback on_saved);
    void runScriptForDoc(EngineSession& session, ScriptDocument& doc, bool force_debug_step);
    void runSectionForDoc(EngineSession& session, ScriptDocument& doc);
    void dispatchDebugActionForDoc(EngineSession& session, ScriptDocument& doc, WireDebugAction action);
    void syncWorkingDirectoryForScriptRun(EngineSession& session, const ScriptDocument& doc) const;
    [[nodiscard]] keel::Array<keel::u16> collectU16Breakpoints(const ScriptDocument& doc) const;
    void recordBreakpointsForFile(keel::StringRef file_path, keel::ArrayRef<keel::usize> lines);
    void applyRegistryBreakpointsToDoc(ScriptDocument& doc);
    void removeRegistryEntriesMatching(keel::StringRef deleted_path, bool is_dir);
    void relocateRegistryEntries(keel::StringRef old_norm, keel::StringRef new_norm, bool is_dir);

    struct BreakpointFileEntry {
        keel::String file_path{};
        keel::Array<keel::usize> lines{};
    };

    keel::Array<keel::Arc<ScriptDocument>> m_docs{};
    keel::Array<BreakpointFileEntry> m_breakpointRegistry{};
    keel::u64 m_breakpointRev = 1u;
    keel::u64 m_lastSyncedBpRev = 0u;
    bool m_lastSyncedStopOnError = false;
    bool m_wasSessionConnected = false;
    keel::i32 m_activeTab = 0;
    keel::u32 m_untitledCounter = 1u;
    keel::u64 m_nextDockId = 1u;
    bool m_activationPending = false;

    bool m_stopOnError = false;
    bool m_changeFolderOnRun = true;
    keel::f32 m_editorZoom = 1.0f;
    guikit::EditorScrollbarMode m_scrollbarMode = guikit::EditorScrollbarMode::Standard;
    keel::String m_ioError{};

    keel::Array<keel::String> m_diagCodeOwners{};
    keel::Array<keel::String> m_diagMsgOwners{};
    keel::Array<keel::String> m_dbgVarNameOwners{};
    keel::Array<keel::String> m_dbgVarValOwners{};
    keel::Array<keel::String> m_dbgVarTypeOwners{};

    keel::Arc<bool> m_panelAlive{keel::make_arc<bool>(true)};
    keel::Array<EditorNavLocation> m_navBack{};
    keel::Array<EditorNavLocation> m_navForward{};
    keel::u32 m_latestDefReqId = 0u;
    keel::String m_pendingInfoToast{};
};

} // namespace numkit::ide
