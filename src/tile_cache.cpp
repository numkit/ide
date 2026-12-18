#include <numkit/ide/tile_cache.hpp>

namespace numkit::ide {

const VarTileResponse* TileCache::findTile(
    keel::u64 slice_key,
    keel::u64 tile_row0,
    keel::u64 tile_col0
) noexcept {
    const TileKey target{m_generation, slice_key, tile_row0, tile_col0};
    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i].key == target) {
            m_entries[i].stamp = ++m_lruStamp;
            return &m_entries[i].tile;
        }
    }
    return nullptr;
}

bool TileCache::isPending(
    keel::u64 slice_key,
    keel::u64 tile_row0,
    keel::u64 tile_col0
) const noexcept {
    const TileKey target{m_generation, slice_key, tile_row0, tile_col0};
    for (keel::usize i = 0u; i < m_pending.size(); ++i) {
        if (m_pending[i].key == target) {
            return true;
        }
    }
    return false;
}

void TileCache::markPending(
    keel::u32 req_id,
    keel::u64 slice_key,
    keel::u64 tile_row0,
    keel::u64 tile_col0
) {
    PendingEntry pe;
    pe.req_id = req_id;
    pe.key = TileKey{m_generation, slice_key, tile_row0, tile_col0};
    m_pending.push_back(pe);
}

void TileCache::completeRequest(keel::u32 req_id, VarTileResponse tile) {
    keel::Optional<TileKey> matched;
    for (keel::usize i = 0u; i < m_pending.size(); ++i) {
        if (m_pending[i].req_id == req_id) {
            matched = m_pending[i].key;
            m_pending.swap_remove(i);
            break;
        }
    }
    if (!matched.has_value() || matched->generation != m_generation) {
        return;
    }

    for (keel::usize i = 0u; i < m_entries.size(); ++i) {
        if (m_entries[i].key == *matched) {
            m_entries[i].tile = keel::move(tile);
            m_entries[i].stamp = ++m_lruStamp;
            ++m_completedCount;
            return;
        }
    }

    if (m_entries.size() >= kMaxCachedTiles) {
        keel::usize victim = 0u;
        keel::u64 oldest = m_entries[0u].stamp;
        for (keel::usize i = 1u; i < m_entries.size(); ++i) {
            if (m_entries[i].stamp < oldest) {
                oldest = m_entries[i].stamp;
                victim = i;
            }
        }
        m_entries[victim].key = *matched;
        m_entries[victim].stamp = ++m_lruStamp;
        m_entries[victim].tile = keel::move(tile);
        ++m_completedCount;
        return;
    }

    CachedEntry ce;
    ce.key = *matched;
    ce.stamp = ++m_lruStamp;
    ce.tile = keel::move(tile);
    m_entries.push_back(keel::move(ce));
    ++m_completedCount;
}

void TileCache::clearPending(keel::u32 req_id) noexcept {
    for (keel::usize i = 0u; i < m_pending.size(); ++i) {
        if (m_pending[i].req_id == req_id) {
            m_pending.swap_remove(i);
            return;
        }
    }
}

void TileCache::invalidateAll() noexcept {
    ++m_generation;
    ++m_completedCount;
    m_entries.clear();
    m_pending.clear();
}

} // namespace numkit::ide
