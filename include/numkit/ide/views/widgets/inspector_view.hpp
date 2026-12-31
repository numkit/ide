#pragma once

#include <guikit/context.hpp>
#include <guikit/core/navigation_history.hpp>
#include <guikit/core/sizing.hpp>
#include <guikit/fields/address_bar.hpp>
#include <guikit/inspector/inspect_source.hpp>
#include <guikit/inspector/views/inspector_view.hpp>
#include <guikit/style/state_color.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/matrix_grid_view.hpp>
#include <numkit/ide/views/widgets/signal_inspector_view.hpp>
#include <numkit/ide/views/widgets/struct_inspector_view.hpp>
#include <numkit/ide/views/widgets/workspace_table_widget.hpp>

namespace numkit::ide {

/// Cached navigable child entry for a struct/cell/container ancestor segment inside `InspectorDocument`.
struct InspectorChildOption {
    keel::String label{};
    keel::String suffix{};
    InspectStep step{};
};

/// Cached child list keyed by the formatted path prefix at a specific breadcrumb depth.
struct InspectorDepthCache {
    keel::String prefix_key{};
    keel::u64 synced_generation = 0u;
    keel::Array<InspectorChildOption> children{};
};

/// Active variable or data/signal file inspection session rendered inside `InspectorModal` or standalone `numkit_workspace`.
struct InspectorDocument {
    InspectorDocument() = default;
    ~InspectorDocument() noexcept {
        if (alive) {
            *alive = false;
        }
    }

    InspectorDocument(const InspectorDocument&) = delete;
    InspectorDocument& operator=(const InspectorDocument&) = delete;

    keel::Arc<bool> alive{keel::make_arc<bool>(true)};
    InspectRoot root{};
    keel::Array<InspectStep> path{};
    keel::String path_input{};
    keel::Array<InspectorDepthCache> depth_cache{};
    keel::Array<keel::String> pending_ancestor_keys{};

    InspectPathResponse inspect_data{};
    bool has_data = false;
    bool inspect_pending = false;
    keel::u64 synced_generation = 0u;
    VarStatsScope synced_child_stats_scope = VarStatsScope::None;
    keel::String error_msg{};

    MatrixGridView matrix_view{};
    StructInspectorView struct_view{};
    SignalInspectorView signal_view{};

    void resetViewsForTarget() noexcept {
        matrix_view.resetForTarget();
        struct_view.resetForTarget();
        signal_view.resetForTarget();
    }

    void invalidateInspect() noexcept {
        inspect_pending = false;
        synced_generation = 0u;
        synced_child_stats_scope = VarStatsScope::None;
    }
};

/// Host-supplied chrome and action callbacks for `InspectorView`.
struct InspectorViewOptions {
    bool show_title_bar = true;          ///< Render top 34 dp title bar (false when OS provides system title bar)
    bool bind_to_window = false;         ///< Bind title bar drag / maximize / OS window controls to host MainWindow
    bool show_var_switcher = true;
    bool show_popout_button = false;     ///< Embedded modal action: open target in a standalone window
    bool show_fullscreen_button = false; ///< Embedded modal action: expand/restore inside the IDE window
    bool show_close_button = false;      ///< Embedded modal action: dismiss modal
    bool is_fullscreen = false;
    bool can_escape_close = false;
    keel::StringRef window_metrics_text{};
    guikit::AxisSize width{guikit::SizeMode::Stretch};
    guikit::AxisSize height{guikit::SizeMode::Stretch};
    guikit::Border border{.width = 0.0f, .radius = 0.0f};
    keel::Function<void()> on_popout{};
    keel::Function<void(keel::StringRef var_name)> on_open_var_in_window{};
    keel::Function<void()> on_toggle_fullscreen{};
    keel::Function<void()> on_close{};
    keel::FunctionRef<void()> on_restart_engine{};
};

/// Shared interactive Workspace, Variable, Data File & Signal Inspector view
/// (zero host dependency: runs inside both `InspectorModal` and standalone `numkit_workspace`).
class InspectorView {
public:
    InspectorView() = default;
    ~InspectorView() noexcept {
        if (m_alive) {
            *m_alive = false;
        }
    }

    InspectorView(const InspectorView&) = delete;
    InspectorView& operator=(const InspectorView&) = delete;

    /// Opens the root Workspace overview table inside the inspector.
    void openWorkspace();

    /// Opens or retargets the inspector onto a typed `InspectRoot` (`WorkspaceVar` or `DataFile`) at optional drill-in `path`.
    void openTarget(const InspectRoot& root, keel::ArrayRef<InspectStep> path = {});

    /// Convenience wrapper opening a Workspace variable `var_name` at optional drill-in `path`.
    void openVariable(keel::StringRef var_name, keel::ArrayRef<InspectStep> path = {});

    /// Convenience wrapper opening an external data or audio file `file_path` at optional drill-in `path`.
    void openDataFile(keel::StringRef file_path, keel::ArrayRef<InspectStep> path = {});

    /// True if `path_or_ext` is inspectable in-process via `guikit::inspector::FileInspectSource`
    /// (MAT, HDF5/NDE, WAV/FLAC/MP3/AIFF/CAF/W64, PNG/JPEG/WebP/TIFF/BMP/GIF, DICOM, CSV/TSV, XLS/XLSX).
    [[nodiscard]] static bool canInspectLocalFile(keel::StringRef path_or_ext) noexcept;

    /// True if `path_or_ext` is a binary data/media/medical/spreadsheet file that should open in the
    /// Inspector rather than the text code editor on double-click / `IdeApp::openFile`.
    [[nodiscard]] static bool isBinaryLocalInspectableFile(keel::StringRef path_or_ext) noexcept;

    [[nodiscard]] guikit::inspector::InspectorView& localFileInspector() noexcept { return m_localFileInspector; }
    [[nodiscard]] const guikit::inspector::InspectorView& localFileInspector() const noexcept { return m_localFileInspector; }
    [[nodiscard]] guikit::inspector::FileInspectSource& localFileSource() noexcept { return m_localFileSource; }

    /// Clears the active document if its root matches Workspace variable `var_name`.
    void closeVariable(keel::StringRef var_name) noexcept;

    /// Clears the active document if its root matches `root`.
    void closeTarget(const InspectRoot& root) noexcept;

    /// Clears the active document and Workspace root state.
    void clear() noexcept;

    /// Navigates one level up in the drill-in breadcrumb path; returns true if popped.
    bool goBack(EngineSession& session);

    /// Renders the complete inspector header, hierarchy path toolbar, slice toolbar, and matrix/struct/signal/workspace body.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        const InspectorViewOptions& opts = {}
    );

    [[nodiscard]] bool isWorkspaceRoot() const noexcept { return m_workspaceRootActive && m_doc == nullptr; }
    [[nodiscard]] bool hasTarget() const noexcept { return m_workspaceRootActive || m_doc != nullptr; }
    [[nodiscard]] bool hasDocument() const noexcept { return m_doc != nullptr; }
    [[nodiscard]] bool canGoBack() const noexcept { return m_doc != nullptr && !m_doc->path.empty(); }
    [[nodiscard]] bool canHistoryBack() const noexcept { return m_navHistory.CanGoBack(); }
    [[nodiscard]] bool canHistoryForward() const noexcept { return m_navHistory.CanGoForward(); }
    [[nodiscard]] bool isEditingCell() const noexcept {
        return m_doc != nullptr && m_doc->matrix_view.isEditingCell();
    }
    [[nodiscard]] bool isModalBusy() const noexcept {
        return isEditingCell() || m_workspaceTable.isRenameModalOpen();
    }
    [[nodiscard]] VarStatsScope requiredWorkspaceStatsScope() const noexcept {
        return isWorkspaceRoot()
            ? requiredVarTableStatsScope(m_listColsMask, m_workspaceTable.sortKey())
            : VarStatsScope::None;
    }

    [[nodiscard]] const InspectorDocument* activeDocument() const noexcept {
        return m_doc.get();
    }
    [[nodiscard]] InspectorDocument* activeDocument() noexcept {
        return m_doc.get();
    }

    [[nodiscard]] const MatrixCopySettings& copySettings() const noexcept { return m_copySettings; }
    void setCopySettings(MatrixCopySettings settings) noexcept {
        settings.custom_precision = keel::clamp(settings.custom_precision, 0, 15);
        m_copySettings = settings;
        if (m_doc != nullptr) {
            m_doc->matrix_view.setCopySettings(m_copySettings);
            m_doc->signal_view.samplesGrid().setCopySettings(m_copySettings);
        }
    }

    [[nodiscard]] const MatrixStatsSettings& statsSettings() const noexcept { return m_statsSettings; }
    void setStatsSettings(MatrixStatsSettings settings) noexcept {
        settings.mask &= kAllStatBarMask;
        m_statsSettings = settings;
        if (m_doc != nullptr) {
            m_doc->matrix_view.setStatsSettings(m_statsSettings);
            m_doc->signal_view.samplesGrid().setStatsSettings(m_statsSettings);
        }
    }

    [[nodiscard]] const InspectorColumnWidthSettings& columnWidthSettings() const noexcept {
        return m_colWidthSettings;
    }
    void setColumnWidthSettings(InspectorColumnWidthSettings settings) noexcept {
        settings.numeric_chars = keel::clamp(settings.numeric_chars, kMinInspectorColChars, kMaxInspectorColChars);
        settings.cell_chars = keel::clamp(settings.cell_chars, kMinInspectorColChars, kMaxInspectorColChars);
        m_colWidthSettings = settings;
        if (m_doc != nullptr) {
            m_doc->matrix_view.setColumnWidthSettings(m_colWidthSettings);
            m_doc->signal_view.samplesGrid().setColumnWidthSettings(m_colWidthSettings);
        }
    }

    [[nodiscard]] InspectorArrayViewMode cellViewMode() const noexcept { return m_cellViewMode; }
    void setCellViewMode(InspectorArrayViewMode mode) noexcept { m_cellViewMode = mode; }

    [[nodiscard]] InspectorArrayViewMode structViewMode() const noexcept { return m_structViewMode; }
    void setStructViewMode(InspectorArrayViewMode mode) noexcept { m_structViewMode = mode; }

    [[nodiscard]] InspectorTableViewMode tableViewMode() const noexcept { return m_tableViewMode; }
    void setTableViewMode(InspectorTableViewMode mode) noexcept { m_tableViewMode = mode; }

    [[nodiscard]] const SignalInspectorSettings& signalSettings() const noexcept { return m_signalSettings; }
    void setSignalSettings(SignalInspectorSettings settings) noexcept {
        settings.split_ratio = keel::clamp(settings.split_ratio, 0.15f, 0.85f);
        m_signalSettings = settings;
        if (m_doc != nullptr) {
            m_doc->signal_view.setSettings(m_signalSettings);
        }
        syncSignalSettingsToLocalFileInspector();
    }

    [[nodiscard]] keel::u32 listColumnsMask() const noexcept { return m_listColsMask; }
    void setListColumnsMask(keel::u32 mask) noexcept {
        m_listColsMask = (mask & kAllVarTableColMask);
    }

    /// Builds standalone window title (`"NumKit Workspace"` or `"NumKit — Inspector (<target>)"`).
    [[nodiscard]] keel::String buildWindowTitle() const;

private:
    void navigateToWorkspace(bool record_history);
    void navigateToTarget(
        EngineSession* session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        bool record_history
    );
    void requestDocumentInspect(EngineSession& session, InspectorDocument& doc);
    void computeDesiredChildStats(
        const InspectorDocument& doc,
        InspectStatsTarget& out_target,
        VarStatsScope& out_scope
    ) const noexcept;
    void prefetchMissingAncestors(EngineSession& session, InspectorDocument& doc);
    void populatePathCompletions(
        EngineSession& session,
        guikit::Context& ui,
        const InspectorDocument* doc,
        keel::StringRef query,
        keel::Array<guikit::AddressBarEntry>& out
    );
    void triggerImportNodeToWorkspace(
        guikit::Context& ui,
        EngineSession& session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path
    );
    void syncSignalSettingsToLocalFileInspector() noexcept;
    void syncSignalSettingsFromLocalFileInspector() noexcept;

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    bool m_workspaceRootActive = false;
    keel::String m_workspacePathInput{};
    WorkspaceTableWidget m_workspaceTable{};
    keel::Arc<InspectorDocument> m_doc{};
    keel::Array<keel::Arc<InspectorDocument>> m_retiredDocs{};
    keel::Array<InspectorDepthCache> m_completeCache{};
    keel::Array<keel::String> m_pendingCompleteKeys{};
    keel::u64 m_completeRevision = 0u;
    guikit::NavigationHistory m_navHistory{};
    MatrixCopySettings m_copySettings{};
    MatrixStatsSettings m_statsSettings{};
    InspectorColumnWidthSettings m_colWidthSettings{};
    InspectorArrayViewMode m_cellViewMode = InspectorArrayViewMode::Grid;
    InspectorArrayViewMode m_structViewMode = InspectorArrayViewMode::List;
    InspectorTableViewMode m_tableViewMode = InspectorTableViewMode::Data;
    SignalInspectorSettings m_signalSettings{};
    keel::u32 m_listColsMask = kDefaultInspectorListColMask;
    keel::u32 m_savedListStatsMask = 0u;
    guikit::inspector::FileInspectSource m_localFileSource{true};
    guikit::inspector::InspectorView m_localFileInspector{};
    keel::u64 m_localFileSyncedWatchGen = 0u;
};

} // namespace numkit::ide
