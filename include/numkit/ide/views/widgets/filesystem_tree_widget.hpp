#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/core/id.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/filesystem_ops.hpp>

namespace numkit::ide {

enum class FilesystemSortKey : keel::u8 {
    Name = 0,
    DateModified,
    Type,
    Size
};

enum class FilesystemGroupMode : keel::u8 {
    None = 0,
    Type,
    Size
};

/// Cached directory tree node representing a folder or file in `FilesystemTreeWidget`.
struct CachedDirNode {
    keel::String name{};
    keel::String full_path{};
    keel::u64 size_bytes = 0u;
    keel::i64 mtime_ns = 0;
    bool is_dir = false;
    bool expanded = false;
    bool loaded = false;
    keel::Array<keel::Arc<CachedDirNode>> children{};
};

/// Filesystem tree browser widget with parent `..` navigation, unified toolbar,
/// optional metadata columns (`Show`), sorting (`Sort By`), grouping (`Group By`), and New File/Folder modals.
class FilesystemTreeWidget {
public:
    using OpenFileCallback = keel::Function<void(keel::StringRef full_path)>;
    using RunScriptCallback = keel::Function<void(keel::StringRef full_path)>;
    using ClipboardChangedCallback = keel::Function<void(const FilesystemClipboard&)>;
    using PathRelocatedCallback = keel::Function<void(keel::StringRef old_path, keel::StringRef new_path, bool is_dir)>;
    using PathDeletedCallback = keel::Function<void(keel::StringRef deleted_path, bool is_dir)>;

    /// Binds an external shared clipboard (e.g. owned by `IdeApp` or `numkit_filesystem`) and change notifier.
    void setSharedClipboard(FilesystemClipboard* shared_clip, ClipboardChangedCallback on_changed = {});

    /// Registers a callback invoked whenever a file or folder is renamed or moved (`Cut + Paste`).
    void setPathRelocatedCallback(PathRelocatedCallback on_relocated);

    /// Registers a callback invoked whenever a file or folder is deleted via the Delete confirmation modal.
    void setPathDeletedCallback(PathDeletedCallback on_deleted);

    [[nodiscard]] const FilesystemClipboard& clipboard() const noexcept {
        return (m_sharedClipboard != nullptr) ? *m_sharedClipboard : m_ownedClipboard;
    }
    [[nodiscard]] bool hasActiveCut() const noexcept {
        return clipboard().op == FilesystemClipboardOp::Cut && clipboard().hasItem();
    }
    void clearActiveCut() noexcept;

    /// Forces reloading the cached directory tree from the active engine CWD.
    void refresh() noexcept { m_needsReload = true; }

    /// Expands parent subdirectories inside the current CWD, clears active filter, and selects `full_path`.
    /// When `await_root_dir` is non-empty, defers selection until `displayedPath()` syncs to `await_root_dir`.
    void revealFile(keel::StringRef full_path, keel::StringRef await_root_dir = {});

    [[nodiscard]] keel::i32 selectedRowIndex() const noexcept { return m_selectedRowIdx; }
    [[nodiscard]] keel::StringRef selectedPath() const noexcept { return m_selectedNodePath.as_ref(); }

    void render(
        guikit::Context& ui,
        EngineSession& session,
        OpenFileCallback on_open_file,
        RunScriptCallback on_run_script = {},
        bool modal_layout = false,
        keel::FunctionRef<void()> on_open_filesystem = {},
        keel::FunctionRef<void()> on_fs_mutated = {},
        keel::FunctionRef<void(keel::StringRef)> on_cwd_changed = {},
        keel::StringRef window_metrics_text = {}
    );

    [[nodiscard]] bool isSubModalOpen() const noexcept {
        return m_newFileOpen || m_newFolderOpen || m_renameOpen || m_deleteConfirmOpen;
    }

    [[nodiscard]] keel::StringRef displayedPath() const noexcept { return m_rootPath.as_ref(); }

    [[nodiscard]] bool showDateModified() const noexcept { return m_showDateModified; }
    void setShowDateModified(bool show) noexcept { m_showDateModified = show; }

    [[nodiscard]] bool showType() const noexcept { return m_showType; }
    void setShowType(bool show) noexcept { m_showType = show; }

    [[nodiscard]] bool showSize() const noexcept { return m_showSize; }
    void setShowSize(bool show) noexcept { m_showSize = show; }

    [[nodiscard]] bool showHiddenFiles() const noexcept { return m_showHiddenFiles; }
    void setShowHiddenFiles(bool show) noexcept { m_showHiddenFiles = show; }

    [[nodiscard]] FilesystemSortKey sortKey() const noexcept { return m_sortKey; }
    void setSortKey(FilesystemSortKey key) noexcept { m_sortKey = key; }

    [[nodiscard]] bool sortAscending() const noexcept { return m_sortAsc; }
    void setSortAscending(bool asc) noexcept { m_sortAsc = asc; }

    [[nodiscard]] FilesystemGroupMode groupMode() const noexcept { return m_groupMode; }
    void setGroupMode(FilesystemGroupMode mode) noexcept { m_groupMode = mode; }

    [[nodiscard]] guikit::Id newFileButtonId() const noexcept { return m_newFileBtnId; }
    [[nodiscard]] guikit::Id newFolderButtonId() const noexcept { return m_newFolderBtnId; }
    [[nodiscard]] guikit::Id refreshButtonId() const noexcept { return m_refreshBtnId; }
    [[nodiscard]] guikit::Rect treeBounds() const noexcept { return m_lastTreeBounds; }

private:
    void populateDirectory(CachedDirNode& dir_node) const;
    void expandAncestorsForReveal(keel::Array<keel::Arc<CachedDirNode>>& nodes, keel::StringRef target_norm) const;
    void reloadRootPreservingExpansion(keel::StringRef extra_expand_path = {});
    void syncToCwd(keel::StringRef cwd);
    void syncToCwdIfNeeded(const EngineSession& session);
    [[nodiscard]] FilesystemClipboard& activeClipboard() noexcept {
        return (m_sharedClipboard != nullptr) ? *m_sharedClipboard : m_ownedClipboard;
    }
    void setClipboardItem(FilesystemClipboardOp op, keel::StringRef path, bool is_dir);
    void clearClipboard();
    void updateClipboardOnRelocate(keel::StringRef old_path, keel::StringRef new_path, bool is_dir);
    void clearClipboardIfMatchesOrInside(keel::StringRef target_path);

    keel::String m_rootPath{};
    keel::String m_filter{};
    keel::u64 m_syncedCwdRev = 0u;
    bool m_needsReload = true;

    bool m_showDateModified = false;
    bool m_showType = false;
    bool m_showSize = false;
    bool m_showHiddenFiles = true;
    FilesystemSortKey m_sortKey = FilesystemSortKey::Name;
    bool m_sortAsc = true;
    FilesystemGroupMode m_groupMode = FilesystemGroupMode::None;

    keel::Array<keel::Arc<CachedDirNode>> m_rootChildren{};

    bool m_newFileOpen = false;
    keel::String m_newFileName{};
    bool m_newFolderOpen = false;
    keel::String m_newFolderName{};
    keel::String m_createTargetDir{};

    bool m_renameOpen = false;
    keel::String m_renameOldPath{};
    keel::String m_renameOldName{};
    keel::String m_renameNewName{};

    bool m_deleteConfirmOpen = false;
    keel::String m_deleteTargetPath{};
    keel::String m_deleteTargetName{};
    bool m_deleteIsDir = false;

    bool m_focusModalInput = false;
    keel::String m_errorMsg{};

    FilesystemClipboard m_ownedClipboard{};
    FilesystemClipboard* m_sharedClipboard = nullptr;
    ClipboardChangedCallback m_onClipboardChanged{};
    PathRelocatedCallback m_onPathRelocated{};
    PathDeletedCallback m_onPathDeleted{};

    guikit::Id m_newFileBtnId{};
    guikit::Id m_newFolderBtnId{};
    guikit::Id m_refreshBtnId{};
    guikit::Id m_lastTreeId{};
    guikit::Rect m_lastTreeBounds{};
    keel::i32 m_selectedRowIdx = -1;
    keel::String m_selectedNodePath{};
    keel::String m_selectedNodeName{};
    bool m_selectedNodeIsDir = false;
    keel::String m_preserveSelectedPath{};
    bool m_preserveWasRename = false;
    keel::String m_pendingRevealPath{};
    keel::String m_pendingRevealRoot{};
};

} // namespace numkit::ide
