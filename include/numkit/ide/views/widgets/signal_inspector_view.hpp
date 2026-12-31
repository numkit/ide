#pragma once

#include <guikit/context.hpp>
#include <guikit/graphics/colormap.hpp>
#include <guikit/signal/signal_view.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/ref.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>
#include <numkit/ide/views/widgets/matrix_grid_view.hpp>

namespace numkit::ide {

/// Active display sub-mode inside `SignalInspectorView`.
enum class SignalInspectorMode : keel::u8 {
    Split = 0,       ///< Synchronized Waveform + Spectrogram panels
    Spectrogram = 1, ///< Full-height Spectrogram heatmap
    Waveform = 2,    ///< Full-height Waveform envelope
    SamplesGrid = 3  ///< Virtualized `[N x C]` numeric matrix grid (`/Samples`)
};

/// Persisted user preferences for `SignalInspectorView` across files and IDE sessions.
struct SignalInspectorSettings {
    SignalInspectorMode display_mode = SignalInspectorMode::Split;
    keel::u32 fft_size = 1024u;
    guikit::FftWindowType fft_window = guikit::FftWindowType::Hann;
    guikit::FrequencyScale freq_scale = guikit::FrequencyScale::Linear;
    guikit::AmplitudeScale amp_scale = guikit::AmplitudeScale::dBFS;
    guikit::Colormap colormap = guikit::Colormap::Inferno;
    keel::f32 split_ratio = 0.44f;

    [[nodiscard]] bool operator==(const SignalInspectorSettings& other) const noexcept {
        return display_mode == other.display_mode &&
               fft_size == other.fft_size &&
               fft_window == other.fft_window &&
               freq_scale == other.freq_scale &&
               amp_scale == other.amp_scale &&
               colormap == other.colormap &&
               split_ratio == other.split_ratio;
    }
    [[nodiscard]] bool operator!=(const SignalInspectorSettings& other) const noexcept {
        return !(*this == other);
    }
};

/// Multi-channel DAW-grade Waveform + Spectrogram + Samples Grid inspector for `InspectNodeKind::Signal`.
class SignalInspectorView {
public:
    static constexpr keel::u32 kDefaultWindowFrames = 524288u;
    using DrillStepCallback = keel::Function<void(InspectStep step)>;

    SignalInspectorView();
    ~SignalInspectorView() noexcept;

    SignalInspectorView(const SignalInspectorView&) = delete;
    SignalInspectorView& operator=(const SignalInspectorView&) = delete;

    void resetForTarget() noexcept;
    void stopPlayback() noexcept;
    [[nodiscard]] bool isPlaying() const noexcept;

    /// Synchronizes overview envelope cache, triggers initial or panned sample-window fetches,
    /// and prepares the embedded `/Samples` matrix grid when in `SamplesGrid` mode.
    void prepareFrame(
        EngineSession& session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        const InspectPathResponse& inspect
    );

    /// Emits channel selector, display mode, STFT/FFT/window/scale/colormap controls,
    /// and `Load Selection` / `Load to Workspace` buttons inside the shared inspector `guikit::Toolbar`.
    void renderToolbarControls(
        guikit::ToolbarScope& tb,
        EngineSession& session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        const InspectPathResponse& inspect,
        const DrillStepCallback& on_drill
    );

    /// Renders either the multi-channel lockstep `guikit::signal::SignalView` stack (with status bar)
    /// or the virtualized `/Samples` `MatrixGridView`.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        const InspectPathResponse& inspect,
        bool can_escape_back = false,
        keel::StringRef window_metrics_text = {}
    );

    [[nodiscard]] const SignalInspectorSettings& settings() const noexcept { return m_settings; }
    void setSettings(SignalInspectorSettings s) noexcept;

    [[nodiscard]] SignalInspectorMode displayMode() const noexcept { return m_settings.display_mode; }
    void setDisplayMode(SignalInspectorMode mode) noexcept { m_settings.display_mode = mode; }

    [[nodiscard]] keel::i32 selectedChannel() const noexcept { return m_selectedChannel; }
    void setSelectedChannel(keel::i32 channel) noexcept { m_selectedChannel = channel; }

    [[nodiscard]] keel::u32 fftSize() const noexcept { return m_settings.fft_size; }
    void setFftSize(keel::u32 fft_size) noexcept { m_settings.fft_size = fft_size; }

    [[nodiscard]] const guikit::SignalSelection& selection() const noexcept { return m_selection; }
    void setSelection(const guikit::SignalSelection& sel) noexcept { m_selection = sel; }

    [[nodiscard]] bool hasLoadedWindow() const noexcept { return m_hasWindow; }
    [[nodiscard]] keel::u32 loadedWindowFrames() const noexcept { return m_windowFrames; }
    [[nodiscard]] keel::u64 loadedWindowStartFrame() const noexcept { return m_windowStartFrame; }

    [[nodiscard]] MatrixGridView& samplesGrid() noexcept { return m_samplesGrid; }
    [[nodiscard]] const MatrixGridView& samplesGrid() const noexcept { return m_samplesGrid; }

private:
    void syncOverviewFromMeta(const WireSignalMeta& meta);
    void requestWindow(
        EngineSession& session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        keel::u64 start_frame,
        keel::u32 frame_count,
        keel::i32 channel
    );
    void triggerImportToWorkspace(
        guikit::Context& ui,
        EngineSession& session,
        const InspectRoot& root,
        keel::ArrayRef<InspectStep> path,
        const WireSignalMeta& meta,
        bool selection_only
    );
    void startOrTogglePlayback(const WireSignalMeta& meta);
    [[nodiscard]] WorkspaceVarEntry buildSamplesMatrixMeta(const InspectPathResponse& inspect) const;
    [[nodiscard]] keel::Array<InspectStep> buildSamplesChildPath(keel::ArrayRef<InspectStep> path) const;

    struct AudioPlayerState;
    keel::UniquePtr<AudioPlayerState> m_player{};

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    SignalInspectorSettings m_settings{};
    bool m_channelInitialized = false;
    keel::i32 m_selectedChannel = -1; ///< `-1` = All Channels Stacked, `0..N-1` = single channel
    keel::f32 m_waveformGain = 1.0f;
    keel::f64 m_viewStartSec = 0.0;
    keel::f64 m_viewEndSec = 0.0;
    keel::f32 m_viewMinFreqHz = 0.0f;
    keel::f32 m_viewMaxFreqHz = 0.0f;
    keel::f64 m_playheadSec = 0.0;
    guikit::SignalSelection m_selection{};
    keel::Array<guikit::SignalMarker> m_markers{};

    keel::u64 m_syncedGeneration = 0u;
    keel::u64 m_overviewTotalFrames = 0u;
    keel::u32 m_overviewChannels = 0u;
    keel::u32 m_overviewBucketsPerChannel = 0u;
    keel::Array<guikit::SignalOverviewBucket> m_overviewBuckets{};

    keel::u64 m_windowReqSeq = 0u;
    bool m_windowPending = false;
    bool m_windowNeedsRefresh = false;
    keel::u64 m_pendingStartFrame = 0u;
    keel::i32 m_pendingChannel = -1;

    bool m_hasWindow = false;
    keel::u64 m_windowStartFrame = 0u;
    keel::u32 m_windowFrames = 0u;
    keel::u32 m_windowChannels = 0u;
    keel::i32 m_windowRequestedChannel = -1;
    keel::Array<keel::f32> m_planarSamples{};
    keel::String m_windowError{};

    MatrixGridView m_samplesGrid{};
};

} // namespace numkit::ide
