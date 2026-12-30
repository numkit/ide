#pragma once

#include <guikit/plot.hpp>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/figure/html_fallback_server.hpp>

namespace numkit::ide {

/// Non-blocking `guikit::plot::IFigureHost` adapter backed by `EngineSession` IPC.
/// Projects `FigureViewResponse` into `guikit::plot::FigureSceneView` zero-copy over data arrays.
class EngineFigureHost final : public guikit::plot::IFigureHost {
public:
    EngineFigureHost() = default;
    ~EngineFigureHost() noexcept override {
        if (m_alive) {
            *m_alive = false;
        }
    }

    EngineFigureHost(const EngineFigureHost&) = delete;
    EngineFigureHost& operator=(const EngineFigureHost&) = delete;

    void bindSession(EngineSession* session) noexcept;
    void setAutoRefreshSuspended(bool suspended) noexcept { m_autoRefreshSuspended = suspended; }
    void clearCache() noexcept;
    void clearTransientState() noexcept;
    void clearViewportOverrides(keel::i32 fig_id = -1) noexcept;

    [[nodiscard]] const FigureViewResponse* cachedWireFigure(keel::i32 fig_id) const noexcept;
    [[nodiscard]] bool hasPreviewData(keel::i32 fig_id) const noexcept;
    [[nodiscard]] keel::usize cachedFigureCount() const noexcept { return m_entries.size(); }

    /// Zero-copy projection of a wire figure response into a `guikit::plot::FigureSceneView`.
    /// Small metadata arrays (colormap LUT, tick label refs, legend entries, boxes, annotations) are allocated in `arena`;
    /// numeric data arrays (`x`, `y`, `z`, `aux1`, `aux2`, `sizes`, `cdata`, `image_pixels`) are referenced directly.
    [[nodiscard]] static guikit::plot::FigureSceneView projectWireFigure(
        const FigureViewResponse& wire,
        keel::Arena& arena
    );

    // ── guikit::plot::IFigureHost ───────────────────────────────────────────
    [[nodiscard]] bool IsConnected() const noexcept override;
    [[nodiscard]] bool IsFigureListReady() const noexcept override;
    [[nodiscard]] keel::StringRef DisconnectedTitle() const noexcept override { return "Disconnected"; }
    [[nodiscard]] keel::u64 SceneGeneration() const noexcept override;
    [[nodiscard]] keel::usize FigureCount() const noexcept override;
    [[nodiscard]] guikit::plot::FigureSummary FigureSummaryAt(keel::usize index) const override;
    [[nodiscard]] keel::i32 ActiveFigureId() const noexcept override;
    [[nodiscard]] keel::StringRef DefaultExportDirectory() const noexcept override;
    [[nodiscard]] bool SupportsVectorPrintExport() const noexcept override { return true; }

    bool TryGetFigureScene(
        keel::i32 figId,
        keel::u64 expectedGen,
        keel::Arena& arena,
        guikit::plot::FigureSceneView& outScene
    ) override;

    bool TryGetCachedPreviewScene(
        keel::i32 figId,
        keel::Arena& arena,
        guikit::plot::FigureSceneView& outScene
    ) override;

    void NotifyViewportOverrides(
        keel::i32 figId,
        keel::u32 viewportW,
        keel::u32 viewportH,
        keel::ArrayRef<guikit::plot::AxesViewportOverride> overrides
    ) override;

    void SetInteractiveViewportMotion(keel::i32 figId, bool activelyMoving) override;

    void CommitAxesLimits(keel::i32 figId, keel::i32 axesId, const guikit::plot::AxesLimitsCommit& commit) override;
    void ResetAxesView(keel::i32 figId, keel::i32 axesId) override;
    void CommitAxesView3D(keel::i32 figId, keel::i32 axesId, keel::f64 azDeg, keel::f64 elDeg) override;
    void SetAxesGrid(keel::i32 figId, keel::i32 axesId, bool majorOn, bool minorOn) override;
    void ToggleAxesLegend(keel::i32 figId, keel::i32 axesId) override;
    void ToggleAxesColorbar(keel::i32 figId, keel::i32 axesId) override;
    void ToggleSeriesVisible(keel::i32 figId, keel::i32 axesId, keel::i32 seriesId) override;
    void SetFigureColormap(keel::i32 figId, keel::i32 axesId, keel::StringRef cmapName) override;
    void ApplyStylePatch(keel::i32 figId, keel::i32 targetAxesId, const guikit::plot::FigureStylePatch& patch) override;
    void DispatchUiEvent(const guikit::plot::UiEventPayload& ev) override;
    void SetActiveFigure(keel::i32 figId) override;
    void CreateFigure() override;
    void ClearFigure(keel::i32 figId) override;
    void CloseFigure(keel::i32 figId) override;

    void RequestAsyncHitTest(const guikit::plot::AsyncHitTestQuery& query) override;
    bool PollAsyncHitTest(guikit::plot::HitTestResult& outResult) override;

    bool ExportFigureToFile(
        keel::i32 figId,
        guikit::plot::ExportFormat fmt,
        keel::StringRef filePath,
        keel::u32 widthPx,
        keel::u32 heightPx,
        guikit::plot::ExportBackgroundMode bgMode = guikit::plot::ExportBackgroundMode::AsShown
    ) override;

    bool ExportFigureToFileAsync(
        keel::i32 figId,
        guikit::plot::ExportFormat fmt,
        keel::StringRef filePath,
        keel::u32 widthPx,
        keel::u32 heightPx,
        guikit::plot::ExportBackgroundMode bgMode,
        keel::Function<void(bool ok, keel::StringRef path)> onDone
    ) override;

    keel::String ConsumeStatusBanner() override;

private:
    struct CachedFigureEntry {
        keel::i32 fig_node_id = -1;
        keel::u64 synced_fig_gen = 0u;
        keel::u64 synced_scene_gen = 0u;
        keel::u64 adopted_push_seq = 0u;
        bool query_pending = false;
        bool queued_refresh = false;
        bool queued_include_overrides = false;
        bool has_data = false;
        bool actively_moving = false;
        bool has_staged_wire = false;
        keel::u64 staged_fig_gen = 0u;
        keel::u64 staged_scene_gen = 0u;
        keel::u32 in_flight_interacts = 0u;
        keel::u32 viewport_w = 960u;
        keel::u32 viewport_h = 640u;
        keel::Array<WireAxesViewOverride> overrides{};
        FigureViewResponse wire_data{};
        FigureViewResponse staged_wire_data{};
        keel::Arc<FigureViewResponse> shared_wire_data{};

        [[nodiscard]] const FigureViewResponse* activeWire() const noexcept {
            if (shared_wire_data) {
                return shared_wire_data.get();
            }
            return has_data ? &wire_data : nullptr;
        }
    };

    [[nodiscard]] CachedFigureEntry* findOrCreateEntry(keel::i32 fig_id);
    [[nodiscard]] const CachedFigureEntry* findEntry(keel::i32 fig_id) const noexcept;
    void pruneClosedEntries();
    void requestRefresh(CachedFigureEntry& entry, bool include_overrides);
    void sendInteract(keel::i32 fig_id, const FigureInteractRequest& req, bool refresh_list = false);

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    EngineSession* m_session = nullptr;
    keel::Array<keel::UniquePtr<CachedFigureEntry>> m_entries{};

    bool m_autoRefreshSuspended = false;
    bool m_hoverHitPending = false;
    bool m_hasCompletedHit = false;
    guikit::plot::HitTestResult m_completedHit{};
    keel::String m_statusBanner{};
    HtmlFallbackServer m_htmlFallback{};
};

} // namespace numkit::ide
