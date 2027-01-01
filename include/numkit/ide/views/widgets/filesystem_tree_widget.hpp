#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/core/id.hpp>
#include <guikit/views/file_explorer.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

using FilesystemSortKey = guikit::FileExplorerSortKey;
using FilesystemGroupMode = guikit::FileExplorerGroupMode;

/// Thin NumKit domain adapter around `guikit::FileExplorer`.
class FilesystemTreeWidget {
public:
    using OpenFileCallback = keel::Function<void(keel::StringRef full_path)>;
    using RunScriptCallback = keel::Function<void(keel::StringRef full_path)>;
    using ClipboardChangedCallback = keel::Function<void(const guikit::FileClipboardData&)>;
    using PathRelocatedCallback = keel::Function<void(keel::StringRef old_path, keel::StringRef new_path, bool is_dir)>;
    using PathDeletedCallback = keel::Function<void(keel::StringRef deleted_path, bool is_dir)>;

    FilesystemTreeWidget();
    ~FilesystemTreeWidget() noexcept;

    void setSharedClipboard(guikit::FileClipboardData* shared_clip, ClipboardChangedCallback on_changed = {});
    void setPathRelocatedCallback(PathRelocatedCallback on_relocated);
    void setPathDeletedCallback(PathDeletedCallback on_deleted);

    [[nodiscard]] const guikit::FileClipboardData& clipboard() const noexcept {
        return m_explorer.Clipboard();
    }
    [[nodiscard]] bool hasActiveCut() const noexcept {
        return m_explorer.HasActiveCut();
    }
    void clearActiveCut() noexcept {
        m_explorer.ClearActiveCut();
    }

    void refresh() noexcept { m_explorer.Refresh(); }
    void setRootBoundary(keel::StringRef root_boundary) {
        m_rootBoundary = root_boundary.empty()
            ? keel::String{}
            : guikit::NormalizePathOrExpandTilde(root_boundary);
    }
    [[nodiscard]] keel::StringRef rootBoundary() const noexcept { return m_rootBoundary.as_ref(); }

    void revealFile(keel::StringRef full_path, keel::StringRef await_root_dir = {}) {
        m_explorer.RevealFile(full_path, await_root_dir);
    }

    [[nodiscard]] keel::i32 selectedRowIndex() const noexcept { return m_explorer.SelectedRowIndex(); }
    [[nodiscard]] keel::StringRef selectedPath() const noexcept { return m_explorer.SelectedPath(); }

    void render(
        guikit::Context& ui,
        EngineSession& session,
        OpenFileCallback on_open_file,
        RunScriptCallback on_run_script = {},
        bool modal_layout = false,
        keel::FunctionRef<void()> on_open_filesystem = {},
        keel::FunctionRef<void()> on_fs_mutated = {},
        keel::FunctionRef<void(keel::StringRef)> on_cwd_changed = {},
        keel::StringRef window_metrics_text = {},
        bool allow_virtual_file_transfer = false
    );

    [[nodiscard]] bool isSubModalOpen() const noexcept { return m_explorer.IsSubModalOpen(); }
    [[nodiscard]] keel::StringRef displayedPath() const noexcept { return m_explorer.DisplayedPath(); }

    [[nodiscard]] bool showDateModified() const noexcept { return m_explorer.ShowDateModified(); }
    void setShowDateModified(bool show) noexcept { m_explorer.SetShowDateModified(show); }

    [[nodiscard]] bool showType() const noexcept { return m_explorer.ShowType(); }
    void setShowType(bool show) noexcept { m_explorer.SetShowType(show); }

    [[nodiscard]] bool showSize() const noexcept { return m_explorer.ShowSize(); }
    void setShowSize(bool show) noexcept { m_explorer.SetShowSize(show); }

    [[nodiscard]] bool showHiddenFiles() const noexcept { return m_explorer.ShowHiddenFiles(); }
    void setShowHiddenFiles(bool show) noexcept { m_explorer.SetShowHiddenFiles(show); }

    [[nodiscard]] FilesystemSortKey sortKey() const noexcept { return m_explorer.SortKey(); }
    void setSortKey(FilesystemSortKey key) noexcept { m_explorer.SetSortKey(key); }

    [[nodiscard]] bool sortAscending() const noexcept { return m_explorer.SortAscending(); }
    void setSortAscending(bool asc) noexcept { m_explorer.SetSortAscending(asc); }

    [[nodiscard]] FilesystemGroupMode groupMode() const noexcept { return m_explorer.GroupMode(); }
    void setGroupMode(FilesystemGroupMode mode) noexcept { m_explorer.SetGroupMode(mode); }

    [[nodiscard]] guikit::Id newFileButtonId() const noexcept { return m_explorer.NewFileButtonId(); }
    [[nodiscard]] guikit::Id newFolderButtonId() const noexcept { return m_explorer.NewFolderButtonId(); }
    [[nodiscard]] guikit::Id refreshButtonId() const noexcept { return m_explorer.RefreshButtonId(); }
    [[nodiscard]] guikit::Rect treeBounds() const noexcept { return m_explorer.TreeBounds(); }

private:
    guikit::FileExplorer m_explorer{};
    EngineSession* m_activeSession = nullptr;
    PathRelocatedCallback m_onPathRelocated{};
    PathDeletedCallback m_onPathDeleted{};
    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    bool m_pendingFsMutated = false;
    keel::String m_pendingImportedReveal{};
    keel::String m_rootBoundary{};
};

} // namespace numkit::ide
