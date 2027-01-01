#pragma once

// Pure engine-free incremental Virtual Filesystem (VFS) delta synchronizer
// between isolated UI and Web Worker memories over NKIP binary IPC frames.
// Strict Keel types only; zero platform macros; zero STL.

#include <keel/algo.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/fs.h>
#include <keel/hash.h>
#include <keel/io.h>
#include <keel/string.h>
#include <keel/utf8.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Tracks a directory tree under a sandbox root and emits/applies minimal
/// chunked `WireVfsSyncBatch` delta frames without echo loops.
class VfsSyncTracker {
public:
    static constexpr keel::u64 kSmallHashLimitBytes = 262144ULL;      // 256 KiB
    static constexpr keel::usize kChunkBytes = 512u * 1024u;        // 512 KiB
    static constexpr keel::usize kFlushBatchBytes = 2u * 1024u * 1024u; // 2 MiB

    struct ApplySummary {
        bool any_changed = false;
        bool scripts_changed = false;
    };

    void setSandboxRoot(keel::StringRef root) {
        if (root.empty() || root == "/") {
            m_sandboxRoot = keel::String::from("/");
            return;
        }
        keel::String norm = keel::path_normalize(root);
        while (norm.size() > 1u && norm.back() == '/') {
            norm = keel::String::from(norm.as_ref().substr(0u, norm.size() - 1u));
        }
        if (norm.empty()) {
            norm = keel::String::from("/");
        }
        m_sandboxRoot = keel::move(norm);
    }

    [[nodiscard]] keel::StringRef sandboxRoot() const noexcept {
        return m_sandboxRoot.as_ref();
    }

    void reset() noexcept {
        m_known.clear();
    }

    void seedBaselineFromDisk(bool include_packages = true) {
        keel::Array<EntryMeta> scanned;
        scanTree(scanned, include_packages);
        m_known = keel::move(scanned);
    }

    /// Scans the sandbox tree, diffs against the last known snapshot, emits
    /// `Remove` / `Mkdir` / chunked `WriteBegin`+`WriteChunk` IPC frames,
    /// and updates the baseline snapshot.
    /// When `include_packages` is false (default per-eval fast path on root "/"),
    /// `/packages` is preserved from the cached baseline without filesystem `stat()` I/O.
    bool captureDeltaFrames(
        IdeMsgType msg_type,
        keel::u32 req_id,
        keel::Array<keel::ipc::Frame>& out_frames,
        bool include_packages = false
    ) {
        keel::Array<EntryMeta> current;
        scanTree(current, include_packages);

        WireVfsSyncBatch batch;
        keel::usize batch_bytes = 0u;
        const keel::usize initial_frames = out_frames.size();

        auto flushBatch = [&]() {
            if (batch.ops.empty()) {
                return;
            }
            if (auto f = encode_vfs_sync_batch(msg_type, req_id, batch); f.is_ok()) {
                out_frames.push_back(keel::move(f.value()));
            }
            batch.ops.clear();
            batch_bytes = 0u;
        };

        // 1. Collect removed entries (or entries that changed file <-> dir kind), deepest paths first.
        keel::Array<keel::String> removed_dirs;
        keel::Array<keel::String> remove_list;
        for (keel::usize i = 0u; i < m_known.size(); ++i) {
            const EntryMeta& prev = m_known[i];
            const keel::usize cur_idx = findEntry(current.as_ref(), prev.vpath.as_ref());
            if (cur_idx == keel::kInvalidIndex || current[cur_idx].is_dir != prev.is_dir) {
                if (prev.is_dir) {
                    removed_dirs.push_back(prev.vpath.clone());
                }
                remove_list.push_back(prev.vpath.clone());
            }
        }
        if (!remove_list.empty()) {
            keel::sort(remove_list.begin(), remove_list.end(), [](const keel::String& a, const keel::String& b) {
                if (a.size() != b.size()) {
                    return a.size() > b.size();
                }
                return a > b;
            });
            for (keel::usize i = 0u; i < remove_list.size(); ++i) {
                const keel::StringRef vp = remove_list[i].as_ref();
                bool covered_by_parent = false;
                for (keel::usize d = 0u; d < removed_dirs.size(); ++d) {
                    const keel::StringRef dp = removed_dirs[d].as_ref();
                    if (isStrictChildPath(dp, vp)) {
                        covered_by_parent = true;
                        break;
                    }
                }
                if (covered_by_parent) {
                    continue;
                }
                WireVfsOp op;
                op.kind = VfsOpKind::Remove;
                op.path = keel::String::from(vp);
                op.is_eof = true;
                batch_bytes += vp.size() + 16u;
                batch.ops.push_back(keel::move(op));
                if (batch_bytes >= kFlushBatchBytes) {
                    flushBatch();
                }
            }
        }

        // 2. Emit Mkdir for new directories, shallowest parent first.
        keel::Array<keel::usize> mkdir_indices;
        for (keel::usize i = 0u; i < current.size(); ++i) {
            if (!current[i].is_dir) {
                continue;
            }
            const keel::usize prev_idx = findEntry(m_known.as_ref(), current[i].vpath.as_ref());
            if (prev_idx == keel::kInvalidIndex || !m_known[prev_idx].is_dir) {
                mkdir_indices.push_back(i);
            }
        }
        if (!mkdir_indices.empty()) {
            keel::sort(mkdir_indices.begin(), mkdir_indices.end(), [&](keel::usize ia, keel::usize ib) {
                const keel::StringRef a = current[ia].vpath.as_ref();
                const keel::StringRef b = current[ib].vpath.as_ref();
                if (a.size() != b.size()) {
                    return a.size() < b.size();
                }
                return a < b;
            });
            for (keel::usize k = 0u; k < mkdir_indices.size(); ++k) {
                const EntryMeta& cur = current[mkdir_indices[k]];
                WireVfsOp op;
                op.kind = VfsOpKind::Mkdir;
                op.path = cur.vpath.clone();
                op.mtime_ns = cur.mtime_ns;
                op.is_eof = true;
                batch_bytes += op.path.size() + 16u;
                batch.ops.push_back(keel::move(op));
                if (batch_bytes >= kFlushBatchBytes) {
                    flushBatch();
                }
            }
        }

        // 3. Emit chunked WriteBegin / WriteChunk for new or modified files.
        keel::Array<keel::u8> chunk_buf;
        for (keel::usize i = 0u; i < current.size(); ++i) {
            const EntryMeta& cur = current[i];
            if (cur.is_dir) {
                continue;
            }
            const keel::usize prev_idx = findEntry(m_known.as_ref(), cur.vpath.as_ref());
            if (prev_idx != keel::kInvalidIndex && !m_known[prev_idx].is_dir && entriesMatch(m_known[prev_idx], cur)) {
                continue;
            }

            const keel::String local_path = virtualToLocal(cur.vpath.as_ref());
            auto file_res = keel::File::open(local_path.as_ref(), keel::FileMode::Read);
            if (!file_res.is_ok()) {
                continue;
            }
            keel::File& f = file_res.value();

            if (cur.size == 0u) {
                WireVfsOp op;
                op.kind = VfsOpKind::WriteBegin;
                op.path = cur.vpath.clone();
                op.mtime_ns = cur.mtime_ns;
                op.is_eof = true;
                batch_bytes += op.path.size() + 16u;
                batch.ops.push_back(keel::move(op));
                if (batch_bytes >= kFlushBatchBytes) {
                    flushBatch();
                }
                continue;
            }

            chunk_buf.resize(kChunkBytes, 0u);
            keel::u64 remaining = cur.size;
            bool first_chunk = true;
            bool read_failed = false;

            while (remaining > 0u) {
                const keel::usize want = (remaining > keel::as<keel::u64>(kChunkBytes))
                    ? kChunkBytes
                    : keel::as<keel::usize>(remaining);
                auto rd = f.read(keel::MutByteRef(chunk_buf.data(), want));
                if (!rd.is_ok()) {
                    read_failed = true;
                    break;
                }
                const keel::usize got = rd.value();
                if (got == 0u) {
                    break;
                }
                remaining -= keel::as<keel::u64>(got);

                WireVfsOp op;
                op.kind = first_chunk ? VfsOpKind::WriteBegin : VfsOpKind::WriteChunk;
                op.path = cur.vpath.clone();
                op.mtime_ns = cur.mtime_ns;
                op.is_eof = (remaining == 0u);
                op.data.resize(got, 0u);
                keel::mem_copy(op.data.data(), chunk_buf.data(), got);
                batch_bytes += op.path.size() + got + 24u;
                batch.ops.push_back(keel::move(op));
                first_chunk = false;

                if (batch_bytes >= kFlushBatchBytes) {
                    flushBatch();
                }
            }

            keel::discard(f.close());
            if (!read_failed && first_chunk) {
                WireVfsOp op;
                op.kind = VfsOpKind::WriteBegin;
                op.path = cur.vpath.clone();
                op.mtime_ns = cur.mtime_ns;
                op.is_eof = true;
                batch_bytes += op.path.size() + 16u;
                batch.ops.push_back(keel::move(op));
            } else if (!read_failed && remaining > 0u) {
                // File shrank concurrently; emit empty EOF chunk so receiver records baseline.
                WireVfsOp op;
                op.kind = VfsOpKind::WriteChunk;
                op.path = cur.vpath.clone();
                op.mtime_ns = cur.mtime_ns;
                op.is_eof = true;
                batch_bytes += op.path.size() + 16u;
                batch.ops.push_back(keel::move(op));
            }
        }

        flushBatch();
        m_known = keel::move(current);
        return out_frames.size() > initial_frames;
    }

    ApplySummary applySyncFrame(keel::ByteRef payload) {
        ApplySummary summary{};
        auto dec = decode_vfs_sync_batch(payload);
        if (!dec.is_ok()) {
            return summary;
        }
        const WireVfsSyncBatch& batch = dec.value();

        for (keel::usize i = 0u; i < batch.ops.size(); ++i) {
            const WireVfsOp& op = batch.ops[i];
            const keel::String vpath = normalizeVirtualPath(op.path.as_ref());
            if (vpath.empty() || vpath == "/" || isConfigSubtreePath(vpath.as_ref())) {
                continue;
            }
            if (m_sandboxRoot.as_ref() == "/" && isExcludedSystemPath(vpath.as_ref())) {
                continue;
            }
            const keel::String local_path = virtualToLocal(vpath.as_ref());
            if (local_path.empty()) {
                continue;
            }

            switch (op.kind) {
            case VfsOpKind::Mkdir: {
                if (keel::fs_create_dirs(local_path.as_ref()).is_ok()) {
                    keel::i64 mt = op.mtime_ns;
                    if (auto st = keel::fs_stat(local_path.as_ref()); st.is_ok()) {
                        mt = st.value().mtime_ns;
                    }
                    upsertEntry(EntryMeta{
                        .vpath = vpath.clone(),
                        .is_dir = true,
                        .size = 0u,
                        .mtime_ns = mt,
                        .small_hash = 0u,
                        .has_small_hash = false
                    });
                    summary.any_changed = true;
                    summary.scripts_changed = true;
                }
                break;
            }
            case VfsOpKind::WriteBegin: {
                const keel::StringRef parent = keel::path_dirname(local_path.as_ref());
                if (!parent.empty() && parent != ".") {
                    keel::discard(keel::fs_create_dirs(parent));
                }
                ensureParentDirsTracked(vpath.as_ref());
                auto file_res = keel::File::open(local_path.as_ref(), keel::FileMode::Write);
                if (!file_res.is_ok()) {
                    break;
                }
                if (!op.data.empty()) {
                    file_res.value().write(op.data.as_ref());
                }
                if (file_res.value().close().is_ok()) {
                    summary.any_changed = true;
                    if (isScriptPath(vpath.as_ref())) {
                        summary.scripts_changed = true;
                    }
                    if (op.is_eof) {
                        refreshTrackedFile(vpath.as_ref(), local_path.as_ref());
                    }
                }
                break;
            }
            case VfsOpKind::WriteChunk: {
                auto file_res = keel::File::open(local_path.as_ref(), keel::FileMode::Append);
                if (!file_res.is_ok()) {
                    break;
                }
                if (!op.data.empty()) {
                    file_res.value().write(op.data.as_ref());
                }
                if (file_res.value().close().is_ok()) {
                    summary.any_changed = true;
                    if (isScriptPath(vpath.as_ref())) {
                        summary.scripts_changed = true;
                    }
                    if (op.is_eof) {
                        refreshTrackedFile(vpath.as_ref(), local_path.as_ref());
                    }
                }
                break;
            }
            case VfsOpKind::Remove: {
                if (m_sandboxRoot.as_ref() == "/") {
                    const keel::String home_vp = resolveRealHomeVirtualPath();
                    if (vpath.as_ref() == home_vp.as_ref() || isStrictChildPath(vpath.as_ref(), home_vp.as_ref())) {
                        break;
                    }
                }
                if (keel::fs_exists(local_path.as_ref())) {
                    keel::discard(keel::fs_remove_all(local_path.as_ref()));
                    summary.any_changed = true;
                    summary.scripts_changed = true;
                }
                removeSubtreeFromKnown(vpath.as_ref());
                break;
            }
            }
        }
        return summary;
    }

private:
    struct EntryMeta {
        keel::String vpath{};
        bool is_dir = false;
        keel::u64 size = 0u;
        keel::i64 mtime_ns = 0;
        keel::u64 small_hash = 0u;
        bool has_small_hash = false;
    };

    [[nodiscard]] static bool isScriptPath(keel::StringRef vpath) noexcept {
        const keel::StringRef ext = keel::path_extension(vpath);
        return keel::ascii_equals_ignore_case(ext, ".m") ||
               keel::ascii_equals_ignore_case(ext, ".nk");
    }

    [[nodiscard]] static bool isStrictChildPath(keel::StringRef parent, keel::StringRef candidate) noexcept {
        if (parent.empty() || candidate.size() <= parent.size()) {
            return false;
        }
        if (parent == "/") {
            return candidate[0u] == '/';
        }
        return candidate.starts_with(parent) && candidate[parent.size()] == '/';
    }

    [[nodiscard]] static bool isConfigSubtreePath(keel::StringRef vpath) noexcept {
        return vpath == "/.config" ||
               vpath.starts_with("/.config/") ||
               vpath.ends_with("/.config") ||
               vpath.contains("/.config/");
    }

    [[nodiscard]] static bool isPackagesSubtreePath(keel::StringRef vpath) noexcept {
        return vpath == "/.numkit" ||
               vpath.starts_with("/.numkit/") ||
               vpath.ends_with("/.numkit") ||
               vpath.contains("/.numkit/");
    }

    [[nodiscard]] static keel::String resolveRealHomeVirtualPath() {
        if (auto hd = keel::fs_home_dir(); hd.is_ok() && !hd.value().empty()) {
            keel::String norm = normalizeVirtualPath(hd.value().as_ref());
            if (!norm.empty() && norm.as_ref() != "/") {
                return norm;
            }
        }
        return keel::String::from("/home/user");
    }

    [[nodiscard]] static bool isExcludedSystemPath(keel::StringRef vpath) noexcept {
        if (vpath == "/dev" || vpath.starts_with("/dev/") ||
            vpath == "/proc" || vpath.starts_with("/proc/") ||
            vpath == "/tmp" || vpath.starts_with("/tmp/") ||
            vpath == "/home/web_user" || vpath.starts_with("/home/web_user/") ||
            vpath == "/.builtin_examples" || vpath.starts_with("/.builtin_examples/") ||
            vpath == "/.builtin_starter" || vpath.starts_with("/.builtin_starter/") ||
            vpath == "/.builtin_workspace" || vpath.starts_with("/.builtin_workspace/") ||
            isConfigSubtreePath(vpath)) {
            return true;
        }
        return false;
    }

    [[nodiscard]] static bool hasTraversalSegment(keel::StringRef raw) noexcept {
        keel::usize pos = 0u;
        while (pos < raw.size()) {
            while (pos < raw.size() && (raw[pos] == '/' || raw[pos] == '\\')) {
                ++pos;
            }
            keel::usize end = pos;
            while (end < raw.size() && raw[end] != '/' && raw[end] != '\\') {
                ++end;
            }
            const keel::StringRef seg = raw.substr(pos, end - pos);
            if (seg == "..") {
                return true;
            }
            pos = end;
        }
        return false;
    }

    [[nodiscard]] static keel::String normalizeVirtualPath(keel::StringRef raw) {
        if (raw.empty() || hasTraversalSegment(raw)) {
            return {};
        }
        keel::String s;
        s.reserve(raw.size() + 1u);
        if (raw[0u] != '/' && raw[0u] != '\\') {
            s.push_back('/');
        }
        s.append(raw);
        keel::String norm = keel::path_normalize(s.as_ref());
        if (norm.empty() || norm[0u] != '/') {
            return {};
        }
        while (norm.size() > 1u && norm.back() == '/') {
            norm = keel::String::from(norm.as_ref().substr(0u, norm.size() - 1u));
        }
        return norm;
    }

    [[nodiscard]] keel::String virtualToLocal(keel::StringRef vpath) const {
        if (vpath.empty() || vpath[0u] != '/' || hasTraversalSegment(vpath)) {
            return {};
        }
        if (m_sandboxRoot.as_ref() == "/") {
            return keel::String::from(vpath);
        }
        if (vpath == "/") {
            return m_sandboxRoot.clone();
        }
        const keel::StringRef rel = vpath.substr(1u);
        return keel::path_normalize(keel::path_join_buf(m_sandboxRoot.as_ref(), rel).as_ref());
    }

    [[nodiscard]] static bool computeSmallFileHash(keel::StringRef local_path, keel::u64& out_hash) noexcept {
        auto bytes_res = keel::fs_read_file(local_path);
        if (!bytes_res.is_ok()) {
            return false;
        }
        const auto& bytes = bytes_res.value();
        out_hash = keel::fnv1a64_bytes(bytes.data(), bytes.size());
        return true;
    }

    [[nodiscard]] static bool entriesMatch(const EntryMeta& a, const EntryMeta& b) noexcept {
        if (a.is_dir != b.is_dir || a.size != b.size) {
            return false;
        }
        if (a.is_dir) {
            return true;
        }
        if (a.has_small_hash && b.has_small_hash) {
            return a.small_hash == b.small_hash;
        }
        return a.mtime_ns == b.mtime_ns;
    }

    [[nodiscard]] static keel::usize findEntry(keel::ArrayRef<EntryMeta> list, keel::StringRef vpath) noexcept {
        keel::usize lo = 0u;
        keel::usize hi = list.size();
        while (lo < hi) {
            const keel::usize mid = lo + (hi - lo) / 2u;
            const keel::StringRef cur = list[mid].vpath.as_ref();
            if (cur == vpath) {
                return mid;
            }
            if (cur < vpath) {
                lo = mid + 1u;
            } else {
                hi = mid;
            }
        }
        return keel::kInvalidIndex;
    }

    void upsertEntry(EntryMeta meta) {
        const keel::usize idx = findEntry(m_known.as_ref(), meta.vpath.as_ref());
        if (idx != keel::kInvalidIndex) {
            m_known[idx] = keel::move(meta);
            return;
        }
        m_known.push_back(keel::move(meta));
        keel::sort(m_known.begin(), m_known.end(), [](const EntryMeta& a, const EntryMeta& b) {
            return a.vpath < b.vpath;
        });
    }

    void ensureParentDirsTracked(keel::StringRef vpath) {
        const bool is_real_root = (m_sandboxRoot.as_ref() == "/");
        const keel::String home_vp = is_real_root ? resolveRealHomeVirtualPath() : keel::String{};
        keel::usize pos = 1u;
        while (pos < vpath.size()) {
            const keel::usize slash = vpath.find('/', pos);
            if (slash == keel::kInvalidIndex) {
                break;
            }
            const keel::StringRef dir_vp = vpath.substr(0u, slash);
            const bool skip_parent = is_real_root && !home_vp.empty() && isStrictChildPath(dir_vp, home_vp.as_ref());
            if (!dir_vp.empty() && !skip_parent && findEntry(m_known.as_ref(), dir_vp) == keel::kInvalidIndex) {
                upsertEntry(EntryMeta{
                    .vpath = keel::String::from(dir_vp),
                    .is_dir = true,
                    .size = 0u,
                    .mtime_ns = 0,
                    .small_hash = 0u,
                    .has_small_hash = false
                });
            }
            pos = slash + 1u;
        }
    }

    void refreshTrackedFile(keel::StringRef vpath, keel::StringRef local_path) {
        auto st = keel::fs_stat(local_path);
        if (!st.is_ok()) {
            return;
        }
        EntryMeta meta;
        meta.vpath = keel::String::from(vpath);
        meta.is_dir = false;
        meta.size = st.value().size;
        meta.mtime_ns = st.value().mtime_ns;
        if (meta.size <= kSmallHashLimitBytes) {
            keel::u64 h = 0u;
            if (computeSmallFileHash(local_path, h)) {
                meta.small_hash = h;
                meta.has_small_hash = true;
            }
        }
        upsertEntry(keel::move(meta));
    }

    void removeSubtreeFromKnown(keel::StringRef vpath) {
        keel::usize write = 0u;
        for (keel::usize i = 0u; i < m_known.size(); ++i) {
            const keel::StringRef cur = m_known[i].vpath.as_ref();
            if (cur == vpath || isStrictChildPath(vpath, cur)) {
                continue;
            }
            if (write != i) {
                m_known[write] = keel::move(m_known[i]);
            }
            ++write;
        }
        while (m_known.size() > write) {
            m_known.pop_back();
        }
    }

    void scanDirRecursive(
        keel::StringRef local_dir,
        keel::StringRef virtual_dir,
        keel::Array<EntryMeta>& out,
        bool include_packages
    ) const {
        if (!keel::fs_is_dir(local_dir)) {
            return;
        }
        const bool is_real_root = (m_sandboxRoot.as_ref() == "/");
        keel::Array<keel::String> child_names;
        keel::Array<bool> child_is_dir;

        keel::discard(keel::fs_read_dir(local_dir, [&](const keel::DirEntry& ent) -> bool {
            if (ent.name == "." || ent.name == "..") {
                return true;
            }
            child_names.push_back(keel::String::from(ent.name));
            child_is_dir.push_back(ent.is_dir);
            return true;
        }));

        for (keel::usize i = 0u; i < child_names.size(); ++i) {
            keel::String child_vp;
            if (virtual_dir == "/") {
                child_vp.reserve(1u + child_names[i].size());
                child_vp.push_back('/');
                child_vp.append(child_names[i].as_ref());
            } else {
                child_vp.reserve(virtual_dir.size() + 1u + child_names[i].size());
                child_vp.append(virtual_dir);
                child_vp.push_back('/');
                child_vp.append(child_names[i].as_ref());
            }

            if (isConfigSubtreePath(child_vp.as_ref())) {
                continue;
            }
            if (!include_packages && isPackagesSubtreePath(child_vp.as_ref())) {
                continue;
            }
            if (is_real_root && isExcludedSystemPath(child_vp.as_ref())) {
                continue;
            }

            const keel::String child_local = keel::path_normalize(
                keel::path_join_buf(local_dir, child_names[i].as_ref()).as_ref()
            );

            if (child_is_dir[i]) {
                keel::i64 mt = 0;
                if (auto st = keel::fs_stat(child_local.as_ref()); st.is_ok()) {
                    mt = st.value().mtime_ns;
                }
                out.push_back(EntryMeta{
                    .vpath = child_vp.clone(),
                    .is_dir = true,
                    .size = 0u,
                    .mtime_ns = mt,
                    .small_hash = 0u,
                    .has_small_hash = false
                });
                scanDirRecursive(child_local.as_ref(), child_vp.as_ref(), out, include_packages);
            } else {
                auto st = keel::fs_stat(child_local.as_ref());
                if (!st.is_ok() || !st.value().is_file) {
                    continue;
                }
                EntryMeta meta;
                meta.vpath = keel::move(child_vp);
                meta.is_dir = false;
                meta.size = st.value().size;
                meta.mtime_ns = st.value().mtime_ns;
                if (meta.size <= kSmallHashLimitBytes) {
                    keel::u64 h = 0u;
                    if (computeSmallFileHash(child_local.as_ref(), h)) {
                        meta.small_hash = h;
                        meta.has_small_hash = true;
                    }
                }
                out.push_back(keel::move(meta));
            }
        }
    }

    [[nodiscard]] static EntryMeta cloneEntryMeta(const EntryMeta& src) {
        return EntryMeta{
            .vpath = src.vpath.clone(),
            .is_dir = src.is_dir,
            .size = src.size,
            .mtime_ns = src.mtime_ns,
            .small_hash = src.small_hash,
            .has_small_hash = src.has_small_hash
        };
    }

    void scanTree(keel::Array<EntryMeta>& out, bool include_packages) const {
        out.clear();
        const keel::String root_local = m_sandboxRoot.clone();
        if (root_local.as_ref() == "/") {
            // Sync `$HOME` (`/home/user`) and `/examples` on every pass; scan `~/.numkit` only on package events.
            const keel::String home_vp = resolveRealHomeVirtualPath();
            const keel::StringRef roots[2] = {home_vp.as_ref(), keel::StringRef("/examples")};
            for (keel::usize r = 0u; r < 2u; ++r) {
                if (!roots[r].empty() && roots[r] != "/" && keel::fs_is_dir(roots[r])) {
                    keel::i64 mt = 0;
                    if (auto st = keel::fs_stat(roots[r]); st.is_ok()) {
                        mt = st.value().mtime_ns;
                    }
                    out.push_back(EntryMeta{
                        .vpath = keel::String::from(roots[r]),
                        .is_dir = true,
                        .size = 0u,
                        .mtime_ns = mt,
                        .small_hash = 0u,
                        .has_small_hash = false
                    });
                    scanDirRecursive(roots[r], roots[r], out, include_packages);
                }
            }
        } else {
            scanDirRecursive(root_local.as_ref(), "/", out, include_packages);
        }
        if (!include_packages) {
            for (keel::usize i = 0u; i < m_known.size(); ++i) {
                if (isPackagesSubtreePath(m_known[i].vpath.as_ref())) {
                    out.push_back(cloneEntryMeta(m_known[i]));
                }
            }
        }
        keel::sort(out.begin(), out.end(), [](const EntryMeta& a, const EntryMeta& b) {
            return a.vpath < b.vpath;
        });
    }

    keel::String m_sandboxRoot{keel::String::from("/")};
    keel::Array<EntryMeta> m_known{};
};

} // namespace numkit::ide
