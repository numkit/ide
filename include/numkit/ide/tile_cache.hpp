#pragma once

#include <keel/array.h>
#include <keel/core.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Bounded LRU tile cache and in-flight request deduplicator for 2D matrix slices.
class TileCache {
public:
    static constexpr keel::usize kMaxCachedTiles = 128u;
    static constexpr keel::usize kMaxInFlightTiles = 8u;

    struct TileKey {
        keel::u64 generation = 0u;
        keel::u64 slice_key = 0u;
        keel::u64 row0 = 0u;
        keel::u64 col0 = 0u;

        [[nodiscard]] bool operator==(const TileKey& other) const noexcept {
            return generation == other.generation &&
                   slice_key == other.slice_key &&
                   row0 == other.row0 &&
                   col0 == other.col0;
        }
    };

    /// Looks up cached tile covering `(slice_key, tile_row0, tile_col0)` for current generation.
    /// Marks hit entries as recently used.
    [[nodiscard]] const VarTileResponse* findTile(
        keel::u64 slice_key,
        keel::u64 tile_row0,
        keel::u64 tile_col0
    ) noexcept;

    /// Returns true if a request for `(slice_key, tile_row0, tile_col0)` at the current generation is already in flight.
    [[nodiscard]] bool isPending(
        keel::u64 slice_key,
        keel::u64 tile_row0,
        keel::u64 tile_col0
    ) const noexcept;

    /// Returns true if another concurrent tile request can be issued.
    [[nodiscard]] bool canIssueRequest() const noexcept {
        return m_pending.size() < kMaxInFlightTiles;
    }

    /// Registers an in-flight tile request ID; caller returns true if `TileKey` matches when completed.
    void markPending(
        keel::u32 req_id,
        keel::u64 slice_key,
        keel::u64 tile_row0,
        keel::u64 tile_col0
    );

    /// Inserts `tile` if `req_id` matches a pending request of the current generation.
    void completeRequest(keel::u32 req_id, VarTileResponse tile);

    /// Removes `req_id` from the in-flight table (e.g. on error response).
    void clearPending(keel::u32 req_id) noexcept;

    /// Clears all cached tiles & pending markers and increments cache generation.
    void invalidateAll() noexcept;

    [[nodiscard]] keel::u64 generation() const noexcept { return m_generation; }
    [[nodiscard]] keel::u64 completedCount() const noexcept { return m_completedCount; }

private:
    struct CachedEntry {
        TileKey key{};
        keel::u64 stamp = 0u;
        VarTileResponse tile{};
    };

    struct PendingEntry {
        keel::u32 req_id = 0u;
        TileKey key{};
    };

    keel::u64 m_generation = 1u;
    keel::u64 m_lruStamp = 0u;
    keel::u64 m_completedCount = 0u;
    keel::Array<CachedEntry> m_entries{};
    keel::Array<PendingEntry> m_pending{};
};

} // namespace numkit::ide
