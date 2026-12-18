#pragma once

#include <keel/atomic.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>
#include <keel/sync.h>
#include <keel/thread.h>

namespace numkit::ide {

enum class FilesystemClipboardOp : keel::u8 {
    None = 0u,
    Copy = 1u,
    Cut = 2u,
};

struct FilesystemClipboard {
    FilesystemClipboardOp op = FilesystemClipboardOp::None;
    keel::String source_path{};
    bool is_dir = false;

    void clear() noexcept;
    void set(FilesystemClipboardOp next_op, keel::StringRef path, bool dir);
    [[nodiscard]] bool hasItem() const noexcept;
    [[nodiscard]] bool isCutTarget(keel::StringRef norm_path) const noexcept;
};

struct FilesystemPasteResult {
    bool ok = false;
    bool was_move = false;
    bool was_noop = false;
    bool is_dir = false;
    keel::String source_path{};
    keel::String dest_path{};
    keel::String error_msg{};
};

/// Validates a single entry basename (not a path). Returns empty `StringRef` when valid, or an error description.
[[nodiscard]] keel::StringRef filesystemValidateEntryName(keel::StringRef name) noexcept;

/// Suggests the first collision-free default basename inside `target_dir`
/// (e.g. `"script1.m"`, `"script2.m"` when `always_number_first == true`, or
/// `"new_folder"`, `"new_folder2"` when `always_number_first == false`).
[[nodiscard]] keel::String filesystemSuggestDefaultName(
    keel::StringRef target_dir,
    keel::StringRef base_stem,
    keel::StringRef ext,
    bool always_number_first
);

/// Resolves a collision-free normalized destination path inside `target_dir` (`foo.m` -> `foo_copy.m` -> `foo_copy2.m`).
[[nodiscard]] keel::String filesystemBuildUniqueCopyPath(
    keel::StringRef target_dir,
    keel::StringRef entry_name,
    bool is_dir
);

/// Executes `Copy` or `Cut` paste of `clip` into `target_dir` safely (manifest-first recursive folder copy,
/// self/subpath cycle prevention, non-destructive collision handling, and cross-volume move fallback).
[[nodiscard]] FilesystemPasteResult filesystemExecutePaste(
    const FilesystemClipboard& clip,
    keel::StringRef target_dir
);

/// Worker-thread-exclusive reactive directory watcher wrapping `keel::FileWatcher` with burst coalescing.
class FilesystemWatcher {
public:
    using WakeFn = keel::Function<void()>;

    FilesystemWatcher() = default;
    ~FilesystemWatcher() noexcept;

    FilesystemWatcher(const FilesystemWatcher&) = delete;
    FilesystemWatcher& operator=(const FilesystemWatcher&) = delete;

    void setWakeCallback(WakeFn wake);
    void setWatchedDir(keel::StringRef dir);
    void stop() noexcept;

    [[nodiscard]] bool consumeDirty() noexcept {
        return m_dirty.exchange(false, keel::MemoryOrder::AcqRel);
    }
    void clearDirty() noexcept {
        m_dirty.store(false, keel::MemoryOrder::Release);
    }

private:
    void triggerWake() noexcept;
    void workerLoop();

    keel::String m_uiCachedDir{};
    keel::Mutex m_dirMutex{};
    keel::CondVar m_cv{};
    keel::String m_targetDir{};
    keel::u64 m_targetSeq = 0u;

    keel::Mutex m_wakeMutex{};
    WakeFn m_wake{};

    keel::Atomic<bool> m_running{false};
    keel::Atomic<bool> m_stop{false};
    keel::Atomic<bool> m_dirty{false};
    keel::Thread m_thread{};
};

} // namespace numkit::ide
