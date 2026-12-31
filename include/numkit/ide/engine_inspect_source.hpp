#pragma once

#include <guikit/inspector/inspect_source.hpp>
#include <guikit/inspector/inspect_types.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Adapter exposing a live out-of-process or in-process `EngineSession` through the
/// `guikit::inspector::IInspectSource` async contract.
///
/// Allows any `guikit::inspector` widget (`InspectorView`, `TensorInspectorView`,
/// `SignalInspectorView`, `ContainerInspectorView`) to inspect and mutate live NumKit
/// Workspace variables (`"A"` or `"var://A"`) as well as engine-side data files
/// (`"file://C:/path/to/data.mat"`).
class EngineInspectSource final : public guikit::inspector::IInspectSource {
public:
    explicit EngineInspectSource(
        EngineSession& session,
        InspectRootKind defaultRootKind = InspectRootKind::WorkspaceVar
    );
    ~EngineInspectSource() noexcept override;

    EngineInspectSource(const EngineInspectSource&) = delete;
    EngineInspectSource& operator=(const EngineInspectSource&) = delete;

    void ClearCache() noexcept;

    bool Pump() noexcept override;
    [[nodiscard]] keel::u64 Generation() const noexcept override;

    bool QueryNode(
        keel::StringRef rootUri,
        keel::ArrayRef<guikit::inspector::InspectStep> path,
        guikit::inspector::InspectNodeSnapshot& outSnapshot,
        bool& outPending
    ) override;

    bool QueryTensorTile(
        keel::StringRef rootUri,
        keel::ArrayRef<guikit::inspector::InspectStep> path,
        const guikit::inspector::InspectSliceSpec& slice,
        keel::u64 startRow,
        keel::u64 startCol,
        keel::u32 rowCount,
        keel::u32 colCount,
        guikit::inspector::InspectTensorTile& outTile,
        bool& outPending
    ) override;

    bool QueryTensorStats(
        keel::StringRef rootUri,
        keel::ArrayRef<guikit::inspector::InspectStep> path,
        const guikit::inspector::InspectSliceSpec& slice,
        guikit::inspector::InspectTensorStats& outStats,
        bool& outPending
    ) override;

    bool QuerySignalWindow(
        keel::StringRef rootUri,
        keel::ArrayRef<guikit::inspector::InspectStep> path,
        keel::u64 startFrame,
        keel::u32 frameCount,
        guikit::inspector::InspectSignalWindow& outWindow,
        bool& outPending
    ) override;

    bool QueryImagePlane(
        keel::StringRef rootUri,
        keel::ArrayRef<guikit::inspector::InspectStep> path,
        keel::u32 pageIndex,
        guikit::inspector::InspectImagePlane& outPlane,
        bool& outPending
    ) override;

    bool CommitTensorCell(
        keel::StringRef rootUri,
        keel::ArrayRef<guikit::inspector::InspectStep> path,
        const guikit::inspector::InspectSliceSpec& slice,
        keel::u64 row,
        keel::u64 col,
        keel::StringRef newValueText,
        keel::String& outError
    ) override;

    [[nodiscard]] InspectRoot ResolveRoot(keel::StringRef rootUri) const;

private:
    struct NodeCacheEntry {
        keel::String key{};
        keel::u64 targetGen = 0u;
        bool pending = false;
        bool ready = false;
        InspectPathResponse rawResp{};
        guikit::inspector::InspectNodeSnapshot snapshot{};
    };

    struct TileCacheEntry {
        keel::String key{};
        keel::u64 targetGen = 0u;
        keel::u64 sliceHash = 0u;
        keel::u64 startRow = 0u;
        keel::u64 startCol = 0u;
        keel::u32 reqRows = 0u;
        keel::u32 reqCols = 0u;
        bool pending = false;
        bool ready = false;
        guikit::inspector::InspectTensorTile tile{};
    };

    struct StatsCacheEntry {
        keel::String key{};
        keel::u64 targetGen = 0u;
        keel::u64 sliceHash = 0u;
        bool pending = false;
        bool ready = false;
        guikit::inspector::InspectTensorStats stats{};
    };

    struct SignalCacheEntry {
        keel::String key{};
        keel::u64 targetGen = 0u;
        keel::u64 startFrame = 0u;
        keel::u32 reqFrames = 0u;
        bool pending = false;
        bool ready = false;
        guikit::inspector::InspectSignalWindow window{};
    };

    [[nodiscard]] keel::Array<InspectStep> ResolveEnginePath(
        const InspectRoot& root,
        keel::ArrayRef<guikit::inspector::InspectStep> gkPath
    ) const;

    EngineSession& m_session;
    InspectRootKind m_defaultRootKind = InspectRootKind::WorkspaceVar;
    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    keel::u64 m_asyncRev = 1u;
    keel::u64 m_lastSeenWsGen = 0u;
    keel::u64 m_lastSeenFileGen = 0u;
    bool m_dirty = false;

    keel::Array<NodeCacheEntry> m_nodes{};
    keel::Array<TileCacheEntry> m_tiles{};
    keel::Array<StatsCacheEntry> m_stats{};
    keel::Array<SignalCacheEntry> m_signals{};
};

} // namespace numkit::ide
