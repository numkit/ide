#pragma once

#include <guikit/context.hpp>
#include <guikit/core/geometry.hpp>
#include <guikit/core/id.hpp>
#include <keel/core.h>
#include <keel/function_ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/filesystem_tree_widget.hpp>

namespace numkit::ide {

/// Dockable `Filesystem` panel wrapping `FilesystemTreeWidget` (`modal_layout = false`).
class FilesystemPanel {
public:
    using OpenFileCallback = FilesystemTreeWidget::OpenFileCallback;
    using RunScriptCallback = FilesystemTreeWidget::RunScriptCallback;

    void refresh() noexcept { m_tree.refresh(); }
    void revealFile(keel::StringRef full_path, keel::StringRef await_root_dir = {}) {
        m_tree.revealFile(full_path, await_root_dir);
    }

    void render(
        guikit::Context& ui,
        EngineSession& session,
        OpenFileCallback on_open_file,
        RunScriptCallback on_run_script = {},
        keel::FunctionRef<void()> on_open_filesystem = {},
        keel::FunctionRef<void()> on_fs_mutated = {},
        keel::FunctionRef<void(keel::StringRef)> on_cwd_changed = {},
        bool allow_virtual_file_transfer = false
    );

    [[nodiscard]] FilesystemTreeWidget& tree() noexcept { return m_tree; }
    [[nodiscard]] const FilesystemTreeWidget& tree() const noexcept { return m_tree; }

    [[nodiscard]] bool isSubModalOpen() const noexcept { return m_tree.isSubModalOpen(); }
    [[nodiscard]] keel::StringRef displayedPath() const noexcept { return m_tree.displayedPath(); }
    [[nodiscard]] keel::i32 selectedRowIndex() const noexcept { return m_tree.selectedRowIndex(); }
    [[nodiscard]] keel::StringRef selectedPath() const noexcept { return m_tree.selectedPath(); }

    [[nodiscard]] bool showDateModified() const noexcept { return m_tree.showDateModified(); }
    void setShowDateModified(bool show) noexcept { m_tree.setShowDateModified(show); }

    [[nodiscard]] bool showType() const noexcept { return m_tree.showType(); }
    void setShowType(bool show) noexcept { m_tree.setShowType(show); }

    [[nodiscard]] bool showSize() const noexcept { return m_tree.showSize(); }
    void setShowSize(bool show) noexcept { m_tree.setShowSize(show); }

    [[nodiscard]] bool showHiddenFiles() const noexcept { return m_tree.showHiddenFiles(); }
    void setShowHiddenFiles(bool show) noexcept { m_tree.setShowHiddenFiles(show); }

    [[nodiscard]] FilesystemSortKey sortKey() const noexcept { return m_tree.sortKey(); }
    void setSortKey(FilesystemSortKey key) noexcept { m_tree.setSortKey(key); }

    [[nodiscard]] bool sortAscending() const noexcept { return m_tree.sortAscending(); }
    void setSortAscending(bool asc) noexcept { m_tree.setSortAscending(asc); }

    [[nodiscard]] FilesystemGroupMode groupMode() const noexcept { return m_tree.groupMode(); }
    void setGroupMode(FilesystemGroupMode mode) noexcept { m_tree.setGroupMode(mode); }

    [[nodiscard]] guikit::Id newFileButtonId() const noexcept { return m_tree.newFileButtonId(); }
    [[nodiscard]] guikit::Id newFolderButtonId() const noexcept { return m_tree.newFolderButtonId(); }
    [[nodiscard]] guikit::Id refreshButtonId() const noexcept { return m_tree.refreshButtonId(); }
    [[nodiscard]] guikit::Rect treeBounds() const noexcept { return m_tree.treeBounds(); }

private:
    FilesystemTreeWidget m_tree{};
};

} // namespace numkit::ide
