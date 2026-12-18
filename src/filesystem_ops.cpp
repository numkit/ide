#include <numkit/ide/filesystem_ops.hpp>

#include <keel/array.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/fs_watch.h>
#include <keel/time.h>
#include <keel/utf8.h>

namespace numkit::ide {

namespace {

struct CopyManifestEntry {
    keel::String rel_path{};
    bool is_dir = false;
};

[[nodiscard]] keel::String stripTrailingSlash(keel::StringRef norm) {
    while (norm.size() > 1u && norm.back() == '/') {
        norm = norm.substr(0u, norm.size() - 1u);
    }
    return keel::String::from(norm);
}

[[nodiscard]] bool isStrictSubpathIgnoreCaseLocal(keel::StringRef dir_norm, keel::StringRef target_norm) noexcept {
    while (dir_norm.size() > 1u && dir_norm.back() == '/') {
        dir_norm = dir_norm.substr(0u, dir_norm.size() - 1u);
    }
    while (target_norm.size() > 1u && target_norm.back() == '/') {
        target_norm = target_norm.substr(0u, target_norm.size() - 1u);
    }
    if (dir_norm.empty() || target_norm.size() <= dir_norm.size()) {
        return false;
    }
    if (!keel::ascii_equals_ignore_case(target_norm.substr(0u, dir_norm.size()), dir_norm)) {
        return false;
    }
    return (dir_norm.back() == '/') || (target_norm[dir_norm.size()] == '/');
}

[[nodiscard]] bool isSamePathOrSubpath(keel::StringRef root_norm, keel::StringRef candidate_norm) noexcept {
    const keel::String r = stripTrailingSlash(root_norm);
    const keel::String c = stripTrailingSlash(candidate_norm);
    if (r.empty() || c.empty()) {
        return false;
    }
    if (keel::ascii_equals_ignore_case(r.as_ref(), c.as_ref())) {
        return true;
    }
    if (keel::fs_same_file(r.as_ref(), c.as_ref())) {
        return true;
    }
    return isStrictSubpathIgnoreCaseLocal(r.as_ref(), c.as_ref()) ||
           keel::fs_is_strict_subpath(r.as_ref(), c.as_ref());
}

[[nodiscard]] bool copyDirectorySnapshot(keel::StringRef src_dir, keel::StringRef dst_dir) {
    const keel::String src_clean = stripTrailingSlash(keel::path_normalize(src_dir).as_ref());
    const keel::String dst_clean = stripTrailingSlash(keel::path_normalize(dst_dir).as_ref());

    keel::Array<CopyManifestEntry> manifest;
    const keel::Error walk_err = keel::fs_walk_dir(src_clean.as_ref(), [&](const keel::DirEntry& ent) -> bool {
        const keel::String ent_norm = keel::path_normalize(ent.full_path);
        if (ent_norm.size() <= src_clean.size() + 1u) {
            return true;
        }
        const keel::usize prefix_len = (src_clean.back() == '/') ? src_clean.size() : (src_clean.size() + 1u);
        if (ent_norm.size() <= prefix_len) {
            return true;
        }
        manifest.push_back(CopyManifestEntry{
            .rel_path = keel::String::from(ent_norm.as_ref().substr(prefix_len)),
            .is_dir = ent.is_dir
        });
        return true;
    });
    if (!walk_err.is_ok()) {
        return false;
    }

    if (!keel::fs_create_dirs(dst_clean.as_ref()).is_ok()) {
        return false;
    }

    for (keel::usize i = 0u; i < manifest.size(); ++i) {
        if (!manifest[i].is_dir) {
            continue;
        }
        const keel::String child_dst = keel::path_normalize(
            keel::path_join(dst_clean.as_ref(), manifest[i].rel_path.as_ref()).as_ref()
        );
        if (!keel::fs_create_dirs(child_dst.as_ref()).is_ok()) {
            return false;
        }
    }

    for (keel::usize i = 0u; i < manifest.size(); ++i) {
        if (manifest[i].is_dir) {
            continue;
        }
        const keel::String child_src = keel::path_normalize(
            keel::path_join(src_clean.as_ref(), manifest[i].rel_path.as_ref()).as_ref()
        );
        const keel::String child_dst = keel::path_normalize(
            keel::path_join(dst_clean.as_ref(), manifest[i].rel_path.as_ref()).as_ref()
        );
        const keel::StringRef parent = keel::path_dirname(child_dst.as_ref());
        if (!parent.empty() && !keel::fs_is_dir(parent)) {
            if (!keel::fs_create_dirs(parent).is_ok()) {
                return false;
            }
        }
        if (!keel::fs_copy_file(child_src.as_ref(), child_dst.as_ref()).is_ok()) {
            return false;
        }
    }
    return true;
}

} // namespace

// ── FilesystemClipboard ───────────────────────────────────────────────────────

void FilesystemClipboard::clear() noexcept {
    op = FilesystemClipboardOp::None;
    source_path.clear();
    is_dir = false;
}

void FilesystemClipboard::set(FilesystemClipboardOp next_op, keel::StringRef path, bool dir) {
    if (next_op == FilesystemClipboardOp::None || path.empty()) {
        clear();
        return;
    }
    op = next_op;
    source_path = keel::path_normalize(path);
    is_dir = dir;
}

bool FilesystemClipboard::hasItem() const noexcept {
    return op != FilesystemClipboardOp::None && !source_path.empty();
}

bool FilesystemClipboard::isCutTarget(keel::StringRef norm_path) const noexcept {
    if (op != FilesystemClipboardOp::Cut || source_path.empty() || norm_path.empty()) {
        return false;
    }
    if (keel::ascii_equals_ignore_case(source_path.as_ref(), norm_path)) {
        return true;
    }
    return keel::fs_same_file(source_path.as_ref(), norm_path);
}

// ── Validation & Paste Helpers ────────────────────────────────────────────────

keel::StringRef filesystemValidateEntryName(keel::StringRef name) noexcept {
    if (name.empty()) {
        return "Name cannot be empty.";
    }
    if (name == "." || name == "..") {
        return "Name cannot be '.' or '..'.";
    }
    const char last = name.back();
    if (last == ' ' || last == '.') {
        return "Name cannot end with a space or dot.";
    }
    for (keel::usize i = 0u; i < name.size(); ++i) {
        const keel::u8 ch = keel::as<keel::u8>(name[i]);
        if (ch < 0x20u) {
            return "Name contains invalid control characters.";
        }
        switch (name[i]) {
            case '/':
            case '\\':
            case ':':
            case '*':
            case '?':
            case '"':
            case '<':
            case '>':
            case '|':
                return "Name cannot contain / \\ : * ? \" < > |";
            default:
                break;
        }
    }
    return {};
}

keel::String filesystemSuggestDefaultName(
    keel::StringRef target_dir,
    keel::StringRef base_stem,
    keel::StringRef ext,
    bool always_number_first
) {
    keel::String first = always_number_first
        ? keel::format("{}1{}", base_stem, ext)
        : keel::format("{}{}", base_stem, ext);
    if (target_dir.empty()) {
        return first;
    }
    if (!keel::fs_exists(keel::path_join(target_dir, first.as_ref()).as_ref())) {
        return first;
    }
    const keel::u32 start_idx = 2u;
    for (keel::u32 idx = start_idx; idx <= 9999u; ++idx) {
        keel::String cand = keel::format("{}{}{}", base_stem, idx, ext);
        if (!keel::fs_exists(keel::path_join(target_dir, cand.as_ref()).as_ref())) {
            return cand;
        }
    }
    return first;
}

keel::String filesystemBuildUniqueCopyPath(
    keel::StringRef target_dir,
    keel::StringRef entry_name,
    bool is_dir
) {
    keel::String cand = keel::path_normalize(keel::path_join(target_dir, entry_name).as_ref());
    if (!keel::fs_exists(cand.as_ref())) {
        return cand;
    }

    keel::StringRef stem = entry_name;
    keel::StringRef ext{};
    if (!is_dir) {
        ext = keel::path_extension(entry_name);
        const keel::StringRef parsed_stem = keel::path_stem(entry_name);
        if (!parsed_stem.empty()) {
            stem = parsed_stem;
        } else {
            stem = entry_name;
            ext = {};
        }
    }

    const keel::String first_name = keel::format("{}_copy{}", stem, ext);
    cand = keel::path_normalize(keel::path_join(target_dir, first_name.as_ref()).as_ref());
    if (!keel::fs_exists(cand.as_ref())) {
        return cand;
    }

    for (keel::u32 idx = 2u; idx <= 9999u; ++idx) {
        const keel::String next_name = keel::format("{}_copy{}{}", stem, idx, ext);
        cand = keel::path_normalize(keel::path_join(target_dir, next_name.as_ref()).as_ref());
        if (!keel::fs_exists(cand.as_ref())) {
            return cand;
        }
    }
    return cand;
}

FilesystemPasteResult filesystemExecutePaste(
    const FilesystemClipboard& clip,
    keel::StringRef target_dir
) {
    FilesystemPasteResult res{};
    if (!clip.hasItem()) {
        res.error_msg = keel::String::from("Clipboard is empty");
        return res;
    }
    if (!keel::fs_exists(clip.source_path.as_ref())) {
        res.error_msg = keel::String::from("Source item no longer exists");
        return res;
    }
    if (target_dir.empty() || !keel::fs_is_dir(target_dir)) {
        res.error_msg = keel::String::from("Destination folder does not exist");
        return res;
    }

    const keel::String src = stripTrailingSlash(keel::path_normalize(clip.source_path.as_ref()).as_ref());
    const bool src_is_dir = keel::fs_is_dir(src.as_ref());
    const keel::StringRef leaf = keel::path_basename(src.as_ref());
    if (leaf.empty()) {
        res.error_msg = keel::String::from("Cannot copy root directory");
        return res;
    }

    keel::String dst_dir = stripTrailingSlash(keel::path_normalize(target_dir).as_ref());
    if (clip.op == FilesystemClipboardOp::Copy && src_is_dir && keel::fs_same_file(src.as_ref(), dst_dir.as_ref())) {
        dst_dir = stripTrailingSlash(keel::path_normalize(keel::path_dirname(src.as_ref())).as_ref());
        if (dst_dir.empty() || keel::fs_same_file(src.as_ref(), dst_dir.as_ref())) {
            res.error_msg = keel::String::from("Cannot duplicate root directory");
            return res;
        }
    }

    if (src_is_dir && isSamePathOrSubpath(src.as_ref(), dst_dir.as_ref())) {
        if (!keel::fs_same_file(src.as_ref(), dst_dir.as_ref())) {
            res.error_msg = keel::String::from("Cannot paste a folder into its own subfolder");
            return res;
        }
    }

    res.is_dir = src_is_dir;
    res.source_path = src.clone();

    if (clip.op == FilesystemClipboardOp::Copy) {
        if (src_is_dir &&
            (isStrictSubpathIgnoreCaseLocal(src.as_ref(), dst_dir.as_ref()) ||
             keel::fs_is_strict_subpath(src.as_ref(), dst_dir.as_ref()))) {
            res.error_msg = keel::String::from("Cannot paste a folder into its own subfolder");
            return res;
        }
        const keel::String dst = filesystemBuildUniqueCopyPath(dst_dir.as_ref(), leaf, src_is_dir);
        const bool ok = src_is_dir
            ? copyDirectorySnapshot(src.as_ref(), dst.as_ref())
            : keel::fs_copy_file(src.as_ref(), dst.as_ref()).is_ok();
        if (!ok) {
            res.error_msg = keel::String::from("Failed to copy item");
            return res;
        }
        res.ok = true;
        res.was_move = false;
        res.dest_path = dst.clone();
        return res;
    }

    // Cut (Move)
    const keel::String src_parent = stripTrailingSlash(keel::path_normalize(keel::path_dirname(src.as_ref())).as_ref());
    if (keel::fs_same_file(src.as_ref(), dst_dir.as_ref()) ||
        (!src_parent.empty() && keel::fs_same_file(src_parent.as_ref(), dst_dir.as_ref()))) {
        res.ok = true;
        res.was_move = false;
        res.was_noop = true;
        res.dest_path = src.clone();
        return res;
    }

    if (src_is_dir &&
        (isStrictSubpathIgnoreCaseLocal(src.as_ref(), dst_dir.as_ref()) ||
         keel::fs_is_strict_subpath(src.as_ref(), dst_dir.as_ref()))) {
        res.error_msg = keel::String::from("Cannot paste a folder into its own subfolder");
        return res;
    }

    const keel::String dst = keel::path_normalize(keel::path_join(dst_dir.as_ref(), leaf).as_ref());
    if (keel::fs_exists(dst.as_ref())) {
        res.error_msg = keel::format("'{}' already exists in destination", leaf);
        return res;
    }

    const keel::Error rn_err = keel::fs_rename(src.as_ref(), dst.as_ref());
    if (!rn_err.is_ok()) {
        const bool copied = src_is_dir
            ? copyDirectorySnapshot(src.as_ref(), dst.as_ref())
            : keel::fs_copy_file(src.as_ref(), dst.as_ref()).is_ok();
        if (!copied) {
            if (keel::fs_exists(dst.as_ref())) {
                keel::discard(src_is_dir ? keel::fs_remove_all(dst.as_ref()) : keel::fs_remove(dst.as_ref()));
            }
            res.error_msg = keel::String::from("Failed to move item");
            return res;
        }
        const keel::Error rm_err = src_is_dir
            ? keel::fs_remove_all(src.as_ref())
            : keel::fs_remove(src.as_ref());
        if (!rm_err.is_ok()) {
            res.error_msg = keel::String::from("Moved copy created, but source could not be removed");
            return res;
        }
    }

    res.ok = true;
    res.was_move = true;
    res.dest_path = dst.clone();
    return res;
}

// ── FilesystemWatcher ─────────────────────────────────────────────────────────

FilesystemWatcher::~FilesystemWatcher() noexcept {
    stop();
}

void FilesystemWatcher::setWakeCallback(WakeFn wake) {
    keel::LockGuard<keel::Mutex> lg(m_wakeMutex);
    m_wake = keel::move(wake);
}

void FilesystemWatcher::triggerWake() noexcept {
    keel::LockGuard<keel::Mutex> lg(m_wakeMutex);
    if (m_wake) {
        m_wake();
    }
}

void FilesystemWatcher::setWatchedDir(keel::StringRef dir) {
    keel::String next_norm;
    if (!dir.empty() && keel::fs_is_dir(dir)) {
        next_norm = stripTrailingSlash(keel::path_normalize(dir).as_ref());
    }
    if (next_norm == m_uiCachedDir) {
        return;
    }

    m_uiCachedDir = next_norm.clone();
    m_dirty.store(false, keel::MemoryOrder::Release);
    {
        keel::LockGuard<keel::Mutex> lg(m_dirMutex);
        m_targetDir = next_norm.clone();
        ++m_targetSeq;
        m_cv.notify_all();
    }

    if (!next_norm.empty() && !m_running.load(keel::MemoryOrder::Acquire)) {
        m_stop.store(false, keel::MemoryOrder::Release);
        m_running.store(true, keel::MemoryOrder::Release);
        auto res = keel::Thread::spawn([this]() {
            workerLoop();
        }, "nk-fswatch");
        if (res.is_ok()) {
            m_thread = keel::move(res.value());
        } else {
            m_running.store(false, keel::MemoryOrder::Release);
        }
    }
}

void FilesystemWatcher::stop() noexcept {
    m_stop.store(true, keel::MemoryOrder::Release);
    {
        keel::LockGuard<keel::Mutex> lg(m_dirMutex);
        m_targetDir.clear();
        ++m_targetSeq;
        m_cv.notify_all();
    }
    if (m_thread.joinable()) {
        m_thread.join();
    }
    m_running.store(false, keel::MemoryOrder::Release);
    m_uiCachedDir.clear();
    m_dirty.store(false, keel::MemoryOrder::Release);
}

void FilesystemWatcher::workerLoop() {
    keel::FileWatcher watcher{};
    keel::String active_dir{};
    keel::u64 applied_seq = 0u;

    while (!m_stop.load(keel::MemoryOrder::Acquire)) {
        bool need_rebind = false;
        keel::String next_dir{};
        {
            keel::UniqueLock<keel::Mutex> lk(m_dirMutex);
            while (!m_stop.load(keel::MemoryOrder::Acquire) &&
                   m_targetSeq == applied_seq &&
                   active_dir.empty()) {
                m_cv.wait(m_dirMutex);
            }
            if (m_stop.load(keel::MemoryOrder::Acquire)) {
                break;
            }
            if (m_targetSeq != applied_seq) {
                next_dir = m_targetDir.clone();
                applied_seq = m_targetSeq;
                need_rebind = true;
            }
        }

        if (need_rebind) {
            watcher.close();
            active_dir.clear();
            if (!next_dir.empty() && keel::fs_is_dir(next_dir.as_ref())) {
                auto fw_res = keel::FileWatcher::create();
                if (fw_res.is_ok()) {
                    const keel::Error werr = fw_res.value().watch_dir(next_dir.as_ref(), /*recursive=*/true);
                    if (werr.is_ok()) {
                        watcher = keel::move(fw_res.value());
                        active_dir = keel::move(next_dir);
                        if (!m_stop.load(keel::MemoryOrder::Acquire)) {
                            m_dirty.store(true, keel::MemoryOrder::Release);
                            triggerWake();
                        }
                    }
                }
            }
            if (!watcher.is_open() && !m_stop.load(keel::MemoryOrder::Acquire)) {
                keel::sleep_ms(35ULL);
            }
            continue;
        }

        if (watcher.is_open()) {
            bool saw_event = false;
            keel::discard(watcher.poll(35ULL, [&](const keel::WatchEvent&) -> bool {
                saw_event = true;
                return true;
            }));

            if (!m_stop.load(keel::MemoryOrder::Acquire) &&
                !active_dir.empty() &&
                !keel::fs_is_dir(active_dir.as_ref())) {
                watcher.close();
                active_dir.clear();
                saw_event = true;
            }

            if (saw_event && !m_stop.load(keel::MemoryOrder::Acquire)) {
                const keel::u64 burst_start_ms = keel::monotonic_ms();
                while (!m_stop.load(keel::MemoryOrder::Acquire) &&
                       (keel::monotonic_ms() - burst_start_ms) < 120ULL &&
                       watcher.is_open()) {
                    bool seq_changed = false;
                    {
                        keel::LockGuard<keel::Mutex> lg(m_dirMutex);
                        seq_changed = (m_targetSeq != applied_seq);
                    }
                    if (seq_changed) {
                        break;
                    }
                    bool more = false;
                    keel::discard(watcher.poll(35ULL, [&](const keel::WatchEvent&) -> bool {
                        more = true;
                        return true;
                    }));
                    if (!more) {
                        break;
                    }
                }
                if (!m_stop.load(keel::MemoryOrder::Acquire)) {
                    m_dirty.store(true, keel::MemoryOrder::Release);
                    triggerWake();
                }
            }
        }
    }

    watcher.close();
}

} // namespace numkit::ide
