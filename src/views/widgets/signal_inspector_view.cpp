#include <numkit/ide/views/widgets/signal_inspector_view.hpp>

#include <guikit/surfaces/toolbar.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/actions/segmented.hpp>
#include <guikit/display/empty_state.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/select.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/toast.hpp>
#include <guikit/style/state_color.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <keel/atomic.h>
#include <keel/format.h>
#include <keel/math.h>
#include <numkit/ide/value_formatter.hpp>

#if defined(NUMKIT_IDE_HAS_AUDIODEVICE)
#include <keel/audiodevice.h>
#endif

namespace numkit::ide {

namespace {

inline constexpr keel::u32 kFftSizeChoices[6] = {256u, 512u, 1024u, 2048u, 4096u, 8192u};
inline constexpr keel::StringRef kFftSizeLabels[6] = {"256", "512", "1024", "2048", "4096", "8192"};

inline constexpr guikit::FftWindowType kWindowChoices[4] = {
    guikit::FftWindowType::Hann,
    guikit::FftWindowType::Hamming,
    guikit::FftWindowType::BlackmanHarris,
    guikit::FftWindowType::Rectangular
};
inline constexpr keel::StringRef kWindowLabels[4] = {"Hann", "Hamming", "Blackman", "Rect"};

inline constexpr guikit::Colormap kColormapChoices[6] = {
    guikit::Colormap::Inferno,
    guikit::Colormap::Viridis,
    guikit::Colormap::Turbo,
    guikit::Colormap::Plasma,
    guikit::Colormap::Magma,
    guikit::Colormap::Grayscale
};
inline constexpr keel::StringRef kColormapLabels[6] = {
    "Inferno", "Viridis", "Turbo", "Plasma", "Magma", "Grayscale"
};

[[nodiscard]] keel::usize findFftChoiceIndex(keel::u32 fft_sz) noexcept {
    for (keel::usize i = 0u; i < 6u; ++i) {
        if (kFftSizeChoices[i] == fft_sz) {
            return i;
        }
    }
    return 2u;
}

[[nodiscard]] keel::usize findWindowChoiceIndex(guikit::FftWindowType wt) noexcept {
    for (keel::usize i = 0u; i < 4u; ++i) {
        if (kWindowChoices[i] == wt) {
            return i;
        }
    }
    return 0u;
}

[[nodiscard]] keel::usize findColormapChoiceIndex(guikit::Colormap cm) noexcept {
    for (keel::usize i = 0u; i < 6u; ++i) {
        if (kColormapChoices[i] == cm) {
            return i;
        }
    }
    return 0u;
}

[[nodiscard]] keel::StringRef formatChannelPillLabel(
    keel::u32 ch_idx,
    keel::u32 total_channels,
    keel::Arena& arena
) {
    if (total_channels == 1u) {
        return "Ch 1 (Mono)";
    }
    if (total_channels == 2u) {
        return (ch_idx == 0u) ? "Ch 1 (L)" : "Ch 2 (R)";
    }
    return keel::format_arena(arena, "Ch {}", ch_idx + 1u);
}

} // namespace

struct SignalInspectorView::AudioPlayerState {
    struct SharedClip {
        keel::Array<keel::f32> planar{};
        keel::u32 channels = 0u;
        keel::u32 windowFrames = 0u;
        keel::u32 endFrame = 0u;
        keel::f64 clipSampleRate = 48000.0;
        keel::u64 globalOffsetFrames = 0u;
        keel::Atomic<keel::u64> playCursorMilliFrames{0u};
        keel::Atomic<keel::u32> active{0u};
    };

    keel::Arc<SharedClip> clip{};
#if defined(NUMKIT_IDE_HAS_AUDIODEVICE)
    keel::audiodevice::AudioContext audioCtx{};
    keel::audiodevice::AudioStream stream{};
#endif
};

SignalInspectorView::SignalInspectorView()
    : m_player(keel::make_unique<AudioPlayerState>()) {}

SignalInspectorView::~SignalInspectorView() noexcept {
    stopPlayback();
    if (m_alive) {
        *m_alive = false;
    }
}

void SignalInspectorView::stopPlayback() noexcept {
    if (!m_player) {
        return;
    }
    if (m_player->clip) {
        m_player->clip->active.store(0u);
    }
#if defined(NUMKIT_IDE_HAS_AUDIODEVICE)
    if (m_player->stream.is_open()) {
        keel::discard(m_player->stream.stop());
        m_player->stream.close();
    }
#endif
}

bool SignalInspectorView::isPlaying() const noexcept {
    if (!m_player || !m_player->clip) {
        return false;
    }
#if defined(NUMKIT_IDE_HAS_AUDIODEVICE)
    return m_player->clip->active.load() != 0u && m_player->stream.is_running();
#else
    return false;
#endif
}

void SignalInspectorView::startOrTogglePlayback(const WireSignalMeta& meta) {
    if (isPlaying()) {
        stopPlayback();
        return;
    }
    stopPlayback();
#if defined(NUMKIT_IDE_HAS_AUDIODEVICE)
    if (!m_hasWindow || m_windowFrames == 0u || m_windowChannels == 0u || m_planarSamples.empty()) {
        return;
    }
    if (!m_player->audioCtx.is_valid()) {
        auto ctxRes = keel::audiodevice::AudioContext::create();
        if (!ctxRes) {
            return;
        }
        m_player->audioCtx = keel::move(ctxRes.value());
    }

    auto devRes = m_player->audioCtx.default_output_device();
    if (!devRes || devRes.value().output_channels == 0u) {
        return;
    }
    const keel::u32 hwOutCh = devRes.value().output_channels < 2u ? 1u : 2u;
    const keel::u32 hwRate = devRes.value().preferred_sample_rate > 0u
        ? devRes.value().preferred_sample_rate
        : 48000u;

    const keel::f64 fs = meta.sample_rate_hz > 1.0 ? meta.sample_rate_hz : 48000.0;
    keel::u32 subStart = 0u;
    keel::u32 subEnd = m_windowFrames;
    if (m_selection.active && m_selection.DurationSec() > 0.005) {
        const keel::u64 selStartGlobal = keel::as<keel::u64>(
            keel::max(0.0, m_selection.MinTimeSec() * fs)
        );
        const keel::u64 selEndGlobal = keel::as<keel::u64>(
            keel::max(0.0, m_selection.MaxTimeSec() * fs)
        );
        if (selEndGlobal > m_windowStartFrame &&
            selStartGlobal < m_windowStartFrame + m_windowFrames) {
            const keel::u64 rel0 = selStartGlobal > m_windowStartFrame ? (selStartGlobal - m_windowStartFrame) : 0u;
            const keel::u64 rel1 = selEndGlobal - m_windowStartFrame;
            subStart = keel::as<keel::u32>(rel0 < m_windowFrames ? rel0 : 0u);
            subEnd = keel::as<keel::u32>(rel1 <= m_windowFrames ? rel1 : m_windowFrames);
        }
    }
    if (subEnd <= subStart) {
        return;
    }

    auto shared = keel::make_arc<AudioPlayerState::SharedClip>();
    shared->channels = m_windowChannels;
    shared->windowFrames = m_windowFrames;
    shared->endFrame = subEnd;
    shared->clipSampleRate = fs;
    shared->globalOffsetFrames = m_windowStartFrame;
    shared->planar = m_planarSamples.clone();
    shared->playCursorMilliFrames.store(keel::as<keel::u64>(subStart) * 1000ULL);
    shared->active.store(1u);

    keel::audiodevice::StreamConfig cfg{};
    cfg.output.channels = hwOutCh;
    cfg.sample_rate = hwRate;
    cfg.buffer_frames = 512u;
    cfg.format = keel::audiodevice::SampleFormat::F32;
    cfg.layout = keel::audiodevice::ChannelLayout::Planar;
    cfg.detect_rt_allocations = true;

    const keel::i32 targetCh = (m_windowRequestedChannel >= 0) ? 0 : m_selectedChannel;
    keel::Arc<AudioPlayerState::SharedClip> cbClip = shared;
    auto streamRes = m_player->audioCtx.open_stream(
        cfg,
        [cbClip, targetCh](keel::audiodevice::ProcessContext& pctx) noexcept -> keel::audiodevice::CallbackResult {
            for (keel::u32 oc = 0u; oc < pctx.output_channels; ++oc) {
                auto dst = pctx.out_channel<keel::f32>(oc);
                for (keel::u32 f = 0u; f < pctx.frame_count; ++f) {
                    dst[f] = 0.0f;
                }
            }
            if (!cbClip || cbClip->active.load() == 0u || cbClip->endFrame == 0u || cbClip->windowFrames == 0u) {
                return keel::audiodevice::CallbackResult::Stop;
            }

            const keel::u64 stepMilli = keel::as<keel::u64>(
                (cbClip->clipSampleRate * 1000.0) / keel::as<keel::f64>(pctx.sample_rate > 0u ? pctx.sample_rate : 48000u)
            );
            keel::u64 curMilli = cbClip->playCursorMilliFrames.load();
            const keel::u64 endMilli = keel::as<keel::u64>(cbClip->endFrame) * 1000ULL;
            if (curMilli >= endMilli) {
                cbClip->active.store(0u);
                return keel::audiodevice::CallbackResult::Stop;
            }

            for (keel::u32 f = 0u; f < pctx.frame_count; ++f) {
                if (curMilli >= endMilli) {
                    cbClip->playCursorMilliFrames.store(endMilli);
                    cbClip->active.store(0u);
                    return keel::audiodevice::CallbackResult::Stop;
                }
                const keel::u32 idx0 = keel::as<keel::u32>(curMilli / 1000ULL);
                const keel::u32 idx1 = (idx0 + 1u < cbClip->endFrame) ? (idx0 + 1u) : idx0;
                const keel::f32 frac = keel::as<keel::f32>(curMilli % 1000ULL) * 0.001f;

                for (keel::u32 oc = 0u; oc < pctx.output_channels; ++oc) {
                    keel::u32 srcCh = 0u;
                    if (targetCh >= 0 && keel::as<keel::u32>(targetCh) < cbClip->channels) {
                        srcCh = keel::as<keel::u32>(targetCh);
                    } else if (oc < cbClip->channels) {
                        srcCh = oc;
                    }
                    const keel::usize base = keel::as<keel::usize>(srcCh) * cbClip->windowFrames;
                    if (base + idx1 < cbClip->planar.size()) {
                        const keel::f32 s0 = cbClip->planar[base + idx0];
                        const keel::f32 s1 = cbClip->planar[base + idx1];
                        pctx.out_channel<keel::f32>(oc)[f] = s0 + (s1 - s0) * frac;
                    }
                }
                curMilli += (stepMilli > 0u ? stepMilli : 1000ULL);
            }
            cbClip->playCursorMilliFrames.store(curMilli);
            return keel::audiodevice::CallbackResult::Continue;
        }
    );
    if (streamRes) {
        m_player->clip = keel::move(shared);
        m_player->stream = keel::move(streamRes.value());
        if (!m_player->stream.start()) {
            m_player->stream.close();
            if (m_player->clip) {
                m_player->clip->active.store(0u);
            }
        }
    }
#else
    keel::discard(meta);
#endif
}

void SignalInspectorView::setSettings(SignalInspectorSettings s) noexcept {
    s.fft_size = kFftSizeChoices[findFftChoiceIndex(s.fft_size)];
    s.split_ratio = keel::clamp(s.split_ratio, 0.15f, 0.85f);
    m_settings = s;
}

void SignalInspectorView::resetForTarget() noexcept {
    stopPlayback();
    m_channelInitialized = false;
    m_selectedChannel = -1;
    m_waveformGain = 1.0f;
    m_viewStartSec = 0.0;
    m_viewEndSec = 0.0;
    m_viewMinFreqHz = 0.0f;
    m_viewMaxFreqHz = 0.0f;
    m_playheadSec = 0.0;
    m_selection = {};
    m_markers.clear();

    m_syncedGeneration = 0u;
    m_overviewTotalFrames = 0u;
    m_overviewChannels = 0u;
    m_overviewBucketsPerChannel = 0u;
    m_overviewBuckets.clear();

    ++m_windowReqSeq;
    m_windowPending = false;
    m_windowNeedsRefresh = false;
    m_pendingStartFrame = 0u;
    m_pendingChannel = -1;

    m_hasWindow = false;
    m_windowStartFrame = 0u;
    m_windowFrames = 0u;
    m_windowChannels = 0u;
    m_windowRequestedChannel = -1;
    m_planarSamples.clear();
    m_windowError.clear();

    m_samplesGrid.resetForTarget();
}

void SignalInspectorView::syncOverviewFromMeta(const WireSignalMeta& meta) {
    if (m_overviewTotalFrames == meta.total_frames &&
        m_overviewChannels == meta.channels &&
        m_overviewBucketsPerChannel == meta.overview_buckets_per_channel &&
        m_overviewBuckets.size() == meta.overview_buckets.size()) {
        return;
    }
    m_overviewTotalFrames = meta.total_frames;
    m_overviewChannels = meta.channels;
    m_overviewBucketsPerChannel = meta.overview_buckets_per_channel;
    m_overviewBuckets.clear();
    m_overviewBuckets.reserve(meta.overview_buckets.size());
    for (keel::usize i = 0u; i < meta.overview_buckets.size(); ++i) {
        const WireSignalOverviewBucket& src_b = meta.overview_buckets[i];
        m_overviewBuckets.push_back(guikit::SignalOverviewBucket{
            .minVal = src_b.min_val,
            .maxVal = src_b.max_val,
            .rmsVal = keel::max(0.0f, src_b.rms_val)
        });
    }
}

WorkspaceVarEntry SignalInspectorView::buildSamplesMatrixMeta(const InspectPathResponse& inspect) const {
    for (keel::usize i = 0u; i < inspect.children.size(); ++i) {
        if (inspect.children[i].name == "Samples") {
            return inspect.children[i].clone();
        }
    }
    WorkspaceVarEntry m;
    m.name = keel::String::from("Samples");
    m.class_name = keel::String::from("single");
    m.kind = VarKind::Matrix;
    m.dtype = WireDType::Float32;
    m.dims.push_back(inspect.signal_meta.total_frames);
    m.dims.push_back(keel::max<keel::u64>(1u, inspect.signal_meta.channels));
    m.numel = inspect.signal_meta.total_frames * keel::max<keel::u64>(1u, inspect.signal_meta.channels);
    m.bytes = m.numel * sizeof(keel::f32);
    return m;
}

keel::Array<InspectStep> SignalInspectorView::buildSamplesChildPath(keel::ArrayRef<InspectStep> path) const {
    keel::Array<InspectStep> out;
    out.reserve(path.size() + 1u);
    for (keel::usize i = 0u; i < path.size(); ++i) {
        out.push_back(path[i].clone());
    }
    out.push_back(InspectStep{StepKind::ChildNode, 0u, keel::String::from("Samples")});
    return out;
}

void SignalInspectorView::requestWindow(
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    keel::u64 start_frame,
    keel::u32 frame_count,
    keel::i32 channel
) {
    if (!session.isConnected() || frame_count == 0u) {
        return;
    }
    if (m_windowPending && m_pendingStartFrame == start_frame && m_pendingChannel == channel) {
        return;
    }

    GetSignalWindowRequest req;
    req.root = root.clone();
    req.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        req.path.push_back(path[i].clone());
    }
    req.start_frame = start_frame;
    req.frame_count = frame_count;
    req.channel = channel;

    const keel::u64 req_seq = ++m_windowReqSeq;
    m_windowPending = true;
    m_pendingStartFrame = start_frame;
    m_pendingChannel = channel;

    keel::Arc<bool> alive = m_alive;
    SignalInspectorView* self = this;
    const keel::u32 rid = session.requestSignalWindow(
        req,
        [alive, self, req_seq, channel](
            keel::u32,
            bool ok,
            GetSignalWindowResponse resp,
            keel::StringRef err
        ) {
            if (!*alive || req_seq != self->m_windowReqSeq) {
                return;
            }
            self->m_windowPending = false;
            if (!ok) {
                self->m_windowError = keel::String::from(
                    err.empty() ? keel::StringRef("Failed to stream signal window") : err
                );
                return;
            }
            self->m_windowError.clear();
            self->m_hasWindow = true;
            self->m_windowNeedsRefresh = false;
            self->m_windowStartFrame = resp.start_frame;
            self->m_windowFrames = keel::as<keel::u32>(resp.frame_count);
            self->m_windowChannels = resp.returned_channels;
            self->m_windowRequestedChannel = channel;
            self->m_planarSamples = keel::move(resp.planar_samples);
        }
    );
    if (rid == 0u) {
        m_windowPending = false;
    }
}

void SignalInspectorView::prepareFrame(
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect
) {
    const WireSignalMeta& meta = inspect.signal_meta;
    const keel::u32 channels = keel::max<keel::u32>(1u, meta.channels);
    const keel::f64 fs = (meta.sample_rate_hz > 0.0) ? meta.sample_rate_hz : 48000.0;
    const keel::f64 total_dur = (meta.duration_sec > 0.0)
        ? meta.duration_sec
        : (keel::as<keel::f64>(meta.total_frames) / fs);

    if (!m_channelInitialized) {
        m_channelInitialized = true;
        m_selectedChannel = (channels <= 4u) ? -1 : 0;
        m_viewStartSec = 0.0;
        m_viewEndSec = total_dur;
        m_viewMinFreqHz = 0.0f;
        m_viewMaxFreqHz = keel::as<keel::f32>(fs * 0.5);
    } else if (m_selectedChannel >= keel::as<keel::i32>(channels)) {
        m_selectedChannel = (channels <= 4u) ? -1 : 0;
    }

    syncOverviewFromMeta(meta);

    const keel::u64 target_gen = session.inspectTargetGeneration(root);
    if (m_syncedGeneration != target_gen) {
        const bool had_prev_gen = (m_syncedGeneration != 0u);
        m_syncedGeneration = target_gen;
        if (had_prev_gen) {
            // Keep existing planar samples visible while refreshing so there is zero EmptyState flicker.
            m_windowNeedsRefresh = true;
            m_windowPending = false;
            ++m_windowReqSeq;
        }
    }

    if (m_settings.display_mode == SignalInspectorMode::SamplesGrid) {
        const WorkspaceVarEntry samples_meta = buildSamplesMatrixMeta(inspect);
        const keel::Array<InspectStep> samples_path = buildSamplesChildPath(path);
        m_samplesGrid.prepareFrame(session, root, samples_path.as_ref(), samples_meta);
        return;
    }

    if (meta.total_frames == 0u || !session.isConnected()) {
        return;
    }

    const keel::i32 desired_req_ch = (channels <= 8u) ? -1 : m_selectedChannel;
    const keel::u32 win_cap = keel::as<keel::u32>(
        keel::min<keel::u64>(meta.total_frames, kDefaultWindowFrames)
    );

    if (!m_hasWindow ||
        m_windowNeedsRefresh ||
        (m_windowRequestedChannel != -1 && m_windowRequestedChannel != desired_req_ch)) {
        keel::u64 start_f = 0u;
        if (meta.total_frames > win_cap && m_viewEndSec > m_viewStartSec) {
            const keel::f64 center_sec = 0.5 * (m_viewStartSec + m_viewEndSec);
            const keel::u64 center_f = keel::as<keel::u64>(keel::max(0.0, center_sec * fs));
            const keel::u64 half_w = win_cap / 2u;
            start_f = (center_f > half_w) ? (center_f - half_w) : 0u;
            if (start_f + win_cap > meta.total_frames) {
                start_f = meta.total_frames - win_cap;
            }
        }
        requestWindow(session, root, path, start_f, win_cap, desired_req_ch);
        return;
    }

    // Out-of-core virtual window pan/zoom tracking for recordings longer than `kDefaultWindowFrames`
    if (meta.total_frames > win_cap && !m_windowPending && m_viewEndSec > m_viewStartSec) {
        const keel::f64 win_start_sec = keel::as<keel::f64>(m_windowStartFrame) / fs;
        const keel::f64 win_end_sec = keel::as<keel::f64>(m_windowStartFrame + m_windowFrames) / fs;
        const keel::f64 win_dur_sec = win_end_sec - win_start_sec;
        const keel::f64 view_span_sec = m_viewEndSec - m_viewStartSec;

        if (view_span_sec <= win_dur_sec * 0.90) {
            const keel::f64 margin = win_dur_sec * 0.12;
            const bool need_left = (m_viewStartSec < win_start_sec + margin) && (m_windowStartFrame > 0u);
            const bool need_right = (m_viewEndSec > win_end_sec - margin) &&
                                    (m_windowStartFrame + m_windowFrames < meta.total_frames);
            if (need_left || need_right) {
                const keel::f64 center_sec = 0.5 * (m_viewStartSec + m_viewEndSec);
                const keel::u64 center_f = keel::as<keel::u64>(keel::max(0.0, center_sec * fs));
                const keel::u64 half_w = win_cap / 2u;
                keel::u64 new_start = (center_f > half_w) ? (center_f - half_w) : 0u;
                if (new_start + win_cap > meta.total_frames) {
                    new_start = meta.total_frames - win_cap;
                }
                if (new_start != m_windowStartFrame) {
                    requestWindow(session, root, path, new_start, win_cap, desired_req_ch);
                }
            }
        }
    }
}

void SignalInspectorView::triggerImportToWorkspace(
    guikit::Context& ui,
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const WireSignalMeta& meta,
    bool selection_only
) {
    if (!session.isConnected()) {
        return;
    }

    ImportInspectedNodeRequest ireq;
    ireq.root = root.clone();
    ireq.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        ireq.path.push_back(path[i].clone());
    }
    ireq.channel = (m_selectedChannel >= 0) ? m_selectedChannel : -1;

    if (selection_only && m_selection.active && m_selection.DurationSec() > 0.0) {
        const keel::f64 fs = (meta.sample_rate_hz > 0.0) ? meta.sample_rate_hz : 48000.0;
        const keel::u64 f0 = keel::min<keel::u64>(
            keel::as<keel::u64>(keel::max(0.0, keel::floor(m_selection.MinTimeSec() * fs))),
            meta.total_frames
        );
        const keel::u64 f1 = keel::min<keel::u64>(
            keel::as<keel::u64>(keel::max(0.0, keel::ceil(m_selection.MaxTimeSec() * fs))),
            meta.total_frames
        );
        if (f1 > f0) {
            ireq.has_frame_range = true;
            ireq.start_frame = f0;
            ireq.frame_count = f1 - f0;
        }
    }

    keel::Arc<bool> alive = m_alive;
    guikit::Context* ui_ptr = &ui;
    keel::discard(session.importInspectedNode(
        ireq,
        [alive, ui_ptr](keel::u32, ImportInspectedNodeResponse ir) {
            if (!*alive) return;
            if (ir.ok) {
                keel::discard(guikit::ShowToast(*ui_ptr, {
                    .title = "Loaded to Workspace",
                    .message = ui_ptr->AllocString(
                        ir.status_msg.empty()
                            ? keel::StringRef("Signal loaded into Workspace")
                            : ir.status_msg.as_ref()
                    ),
                    .variant = guikit::UiVariant::Success,
                    .duration = 3.0f
                }));
            } else {
                keel::discard(guikit::ShowToast(*ui_ptr, {
                    .title = "Import Failed",
                    .message = ui_ptr->AllocString(ir.error_msg.as_ref()),
                    .variant = guikit::UiVariant::Danger,
                    .duration = 4.0f
                }));
            }
            ui_ptr->RequestRepaint(2);
        }
    ));
}

void SignalInspectorView::renderToolbarControls(
    guikit::ToolbarScope& tb,
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect,
    const DrillStepCallback& on_drill
) {
    guikit::Context& ui = tb.Ctx();
    const WireSignalMeta& meta = inspect.signal_meta;
    const keel::u32 channels = keel::max<keel::u32>(1u, meta.channels);

    // 0. Live Audio Preview Play / Stop Button
#if defined(NUMKIT_IDE_HAS_AUDIODEVICE)
    {
        const bool playing = isPlaying();
        if (guikit::Button(ui, {
            .text = playing ? "Stop" : "Play",
            .icon = playing ? guikit::Icon::Stop() : guikit::Icon::Play(),
            .tooltip = playing
                ? "Stop audio preview (Space)"
                : "Play active window or time selection (Space)",
            .disabled = !m_hasWindow || m_windowFrames == 0u,
            .size = guikit::UiSize::Sm,
            .style = playing ? guikit::ButtonStyle::Solid : guikit::ButtonStyle::Soft,
            .variant = playing ? guikit::UiVariant::Danger : guikit::UiVariant::Success
        })) {
            startOrTogglePlayback(meta);
            ui.RequestRepaint(2);
        }
    }
#endif

    // 1. Display Mode Segmented Control (`Split`, `Spectrogram`, `Waveform`, `Samples`)
    {
        const guikit::SegmentedItem mode_items[4] = {
            {.text = "Split"},
            {.text = "Spectrogram", .compactText = "Spec"},
            {.text = "Waveform", .compactText = "Wave"},
            {.text = "Samples"}
        };
        keel::discard(guikit::Segmented(
            ui,
            m_settings.display_mode,
            keel::ArrayRef<guikit::SegmentedItem>(mode_items, 4u),
            {.equalWidth = false, .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
        ));
    }

    if (m_settings.display_mode == SignalInspectorMode::SamplesGrid) {
        const WorkspaceVarEntry samples_meta = buildSamplesMatrixMeta(inspect);
        const keel::Array<InspectStep> samples_path = buildSamplesChildPath(path);
        m_samplesGrid.renderToolbarControls(
            tb, session, root, samples_path.as_ref(), samples_meta
        );
    } else {
        // 2. Channel Selector (`All Stacked` vs `Ch 1..N`)
        if (channels > 1u) {
            keel::SmallArray<guikit::SelectItem, 10> ch_opts;
            ch_opts.reserve(keel::as<keel::usize>(channels) + 1u);
            ch_opts.push_back(guikit::SelectItem{.text = "All Stacked", .compactText = "All Ch"});
            for (keel::u32 ch = 0u; ch < channels; ++ch) {
                ch_opts.push_back(guikit::SelectItem{
                    .text = formatChannelPillLabel(ch, channels, ui.GetArena())
                });
            }
            keel::usize sel_idx = (m_selectedChannel < 0)
                ? 0u
                : keel::as<keel::usize>(m_selectedChannel + 1);
            auto ch_scope = ui.IdScope("sig_ch_sel");
            const guikit::Response ch_res = guikit::Select(ui, sel_idx, ch_opts.as_ref(), {
                .tooltip = "Select channel or stacked lockstep multi-channel view",
                .size = guikit::UiSize::Sm,
                .width = guikit::SizeMode::Fit
            });
            if (ch_res.changed) {
                m_selectedChannel = (sel_idx == 0u) ? -1 : keel::as<keel::i32>(sel_idx - 1u);
                ui.RequestRepaint(2);
            }
        }

        const bool has_spec = (m_settings.display_mode != SignalInspectorMode::Waveform);
        const bool has_wave = (m_settings.display_mode != SignalInspectorMode::Spectrogram);

        if (has_spec) {
            keel::discard(tb.Label("FFT"));
            keel::usize fft_idx = findFftChoiceIndex(m_settings.fft_size);
            {
                auto fft_scope = ui.IdScope("sig_fft_sz");
                if (guikit::Select(
                    ui,
                    fft_idx,
                    keel::ArrayRef<keel::StringRef>(kFftSizeLabels, 6u),
                    {.tooltip = "STFT FFT window size", .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
                ).changed) {
                    m_settings.fft_size = kFftSizeChoices[fft_idx];
                }
            }

            keel::usize win_idx = findWindowChoiceIndex(m_settings.fft_window);
            {
                auto win_scope = ui.IdScope("sig_fft_win");
                if (guikit::Select(
                    ui,
                    win_idx,
                    keel::ArrayRef<keel::StringRef>(kWindowLabels, 4u),
                    {.tooltip = "STFT windowing function", .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
                ).changed) {
                    m_settings.fft_window = kWindowChoices[win_idx];
                }
            }

            const keel::StringRef freq_labels[2] = {"Lin Hz", "Log Hz"};
            keel::discard(guikit::Segmented(
                ui,
                m_settings.freq_scale,
                keel::ArrayRef<keel::StringRef>(freq_labels, 2u),
                {.equalWidth = false, .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
            ));

            keel::usize cmap_idx = findColormapChoiceIndex(m_settings.colormap);
            {
                auto cm_scope = ui.IdScope("sig_cmap");
                if (guikit::Select(
                    ui,
                    cmap_idx,
                    keel::ArrayRef<keel::StringRef>(kColormapLabels, 6u),
                    {.tooltip = "Spectrogram colormap", .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
                ).changed) {
                    m_settings.colormap = kColormapChoices[cmap_idx];
                }
            }
        }

        if (has_wave) {
            const keel::StringRef amp_labels[2] = {"dBFS", "Lin"};
            keel::discard(guikit::Segmented(
                ui,
                m_settings.amp_scale,
                keel::ArrayRef<keel::StringRef>(amp_labels, 2u),
                {.equalWidth = false, .size = guikit::UiSize::Sm, .width = guikit::SizeMode::Fit}
            ));
        }
    }

    if (on_drill) {
        if (guikit::Button(ui, {
            .text = "Metadata",
            .icon = guikit::Icon::Info(),
            .tooltip = "Inspect audio header and metadata fields",
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Ghost,
            .compactText = "Meta"
        })) {
            on_drill(InspectStep{StepKind::ChildNode, 0u, keel::String::from("Metadata")});
        }
    }

    tb.Spacer();

    if (m_settings.display_mode != SignalInspectorMode::SamplesGrid &&
        m_selection.active &&
        m_selection.DurationSec() > 0.0) {
        if (guikit::Button(ui, {
            .text = "Load Selection",
            .icon = guikit::Icon::Download(),
            .tooltip = "Import selected time range (and active channel filter) into Workspace",
            .disabled = !session.isConnected(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Soft,
            .variant = guikit::UiVariant::Secondary,
            .compactText = "Load Sel"
        })) {
            triggerImportToWorkspace(ui, session, root, path, meta, /*selection_only=*/true);
        }
    }

    if (inspect.can_import_to_workspace) {
        if (guikit::Button(ui, {
            .text = "Load to Workspace",
            .icon = guikit::Icon::Download(),
            .tooltip = (m_selectedChannel >= 0 && channels > 1u)
                ? "Import active audio channel and sample rate into Workspace"
                : "Import full audio matrix [N x C] and sample rate into Workspace",
            .disabled = !session.isConnected(),
            .size = guikit::UiSize::Sm,
            .style = guikit::ButtonStyle::Soft,
            .variant = guikit::UiVariant::Primary,
            .compactText = "Load"
        })) {
            triggerImportToWorkspace(ui, session, root, path, meta, /*selection_only=*/false);
        }
    }
}

void SignalInspectorView::render(
    guikit::Context& ui,
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path,
    const InspectPathResponse& inspect,
    bool can_escape_back,
    keel::StringRef window_metrics_text
) {
    prepareFrame(session, root, path, inspect);

    if (m_settings.display_mode == SignalInspectorMode::SamplesGrid) {
        const WorkspaceVarEntry samples_meta = buildSamplesMatrixMeta(inspect);
        const keel::Array<InspectStep> samples_path = buildSamplesChildPath(path);
        m_samplesGrid.render(
            ui,
            session,
            root,
            samples_path.as_ref(),
            samples_meta,
            {},
            can_escape_back,
            /*read_only=*/true,
            /*render_internal_chrome=*/false,
            {},
            window_metrics_text
        );
        return;
    }

    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    const WireSignalMeta& meta = inspect.signal_meta;
    const keel::u32 total_channels = keel::max<keel::u32>(1u, meta.channels);
    const keel::f32 fs_f32 = (meta.sample_rate_hz > 0.0)
        ? keel::as<keel::f32>(meta.sample_rate_hz)
        : 48000.0f;

    if (!ui.WantsTextInput() && !ui.GetOpenPopupId().IsValid() && ui.ConsumeKey(guikit::Key::Space)) {
        startOrTogglePlayback(meta);
    }
    if (isPlaying() && m_player && m_player->clip) {
        const keel::u64 curMilli = m_player->clip->playCursorMilliFrames.load();
        const keel::f64 curFrames = keel::as<keel::f64>(m_player->clip->globalOffsetFrames) +
                                    (keel::as<keel::f64>(curMilli) * 0.001);
        const keel::f64 fs = meta.sample_rate_hz > 1.0 ? meta.sample_rate_hz : 48000.0;
        m_playheadSec = curFrames / fs;
        ui.RequestRepaint(1);
    }

    guikit::SignalDisplayMode gk_mode = guikit::SignalDisplayMode::Split;
    if (m_settings.display_mode == SignalInspectorMode::Spectrogram) {
        gk_mode = guikit::SignalDisplayMode::SpectrogramOnly;
    } else if (m_settings.display_mode == SignalInspectorMode::Waveform) {
        gk_mode = guikit::SignalDisplayMode::WaveformOnly;
    }

    bool any_hovered_plot = false;
    guikit::SignalViewResponse hovered_resp{};

    if (auto outer = guikit::Column(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = guikit::SizeMode::Stretch,
        .height = guikit::SizeMode::Stretch
    })) {
        if (!m_windowError.empty()) {
            if (auto err_box = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .padding = guikit::Padding::All(16.0f),
                .align = guikit::Alignment::Center,
                .justify = guikit::Justify::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.surface}
            })) {
                guikit::Tag(ui, m_windowError.as_ref(), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }
        } else if (!m_hasWindow && meta.total_frames > 0u) {
            if (auto load_box = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.surface}
            })) {
                keel::discard(guikit::EmptyState(ui, "Decoding signal frames..."));
            }
        } else if (meta.total_frames == 0u) {
            if (auto empty_box = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.surface}
            })) {
                keel::discard(guikit::EmptyState(ui, "Empty signal (0 samples)"));
            }
        } else {
            const keel::u32 first_ch = (m_selectedChannel < 0)
                ? 0u
                : keel::as<keel::u32>(m_selectedChannel);
            const keel::u32 ch_count = (m_selectedChannel < 0) ? total_channels : 1u;

            if (auto stack = guikit::Column(ui, {
                .gap = 0.0f,
                .padding = guikit::Padding::All(0.0f),
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            })) {
                for (keel::u32 ci = 0u; ci < ch_count; ++ci) {
                    const keel::u32 ch_idx = first_ch + ci;
                    if (ci > 0u) {
                        guikit::Separator(ui);
                    }

                    keel::ArrayRef<keel::f32> ch_samples{};
                    if (m_windowFrames > 0u) {
                        const keel::usize plane_idx = (m_windowRequestedChannel >= 0)
                            ? 0u
                            : keel::as<keel::usize>(ch_idx);
                        const keel::usize plane_off = plane_idx * keel::as<keel::usize>(m_windowFrames);
                        if (plane_off + m_windowFrames <= m_planarSamples.size()) {
                            ch_samples = keel::ArrayRef<keel::f32>(
                                m_planarSamples.data() + plane_off,
                                m_windowFrames
                            );
                        }
                    }

                    keel::ArrayRef<guikit::SignalOverviewBucket> ch_overview{};
                    if (m_overviewBucketsPerChannel > 0u && ch_idx < m_overviewChannels) {
                        const keel::usize ov_off =
                            keel::as<keel::usize>(ch_idx) * m_overviewBucketsPerChannel;
                        if (ov_off + m_overviewBucketsPerChannel <= m_overviewBuckets.size()) {
                            ch_overview = keel::ArrayRef<guikit::SignalOverviewBucket>(
                                m_overviewBuckets.data() + ov_off,
                                m_overviewBucketsPerChannel
                            );
                        }
                    }

                    guikit::SignalViewOptions sv_opts{};
                    sv_opts.sampleRate = fs_f32;
                    sv_opts.displayMode = gk_mode;
                    sv_opts.splitRatio = m_settings.split_ratio;
                    sv_opts.amplitudeScale = m_settings.amp_scale;
                    sv_opts.frequencyScale = m_settings.freq_scale;
                    sv_opts.colormap = m_settings.colormap;
                    sv_opts.fftWindow = m_settings.fft_window;
                    sv_opts.fftSize = m_settings.fft_size;
                    sv_opts.waveformGain = m_waveformGain;
                    sv_opts.showOverviewBar = (ci == 0u);
                    sv_opts.showTimeRuler = (ci == 0u) || (ci + 1u == ch_count);
                    sv_opts.channelLabel = (total_channels > 1u)
                        ? guikit::UiText(formatChannelPillLabel(ch_idx, total_channels, ui.GetArena()))
                        : guikit::UiText{};
                    sv_opts.splitRatioBinding = m_settings.split_ratio;
                    sv_opts.waveformGainBinding = m_waveformGain;
                    sv_opts.playheadTimeSec = m_playheadSec;
                    sv_opts.selection = m_selection;
                    sv_opts.markers = m_markers;
                    sv_opts.viewStartSecBinding = m_viewStartSec;
                    sv_opts.viewEndSecBinding = m_viewEndSec;
                    sv_opts.viewMinFreqHzBinding = m_viewMinFreqHz;
                    sv_opts.viewMaxFreqHzBinding = m_viewMaxFreqHz;
                    sv_opts.totalSignalFrames = meta.total_frames;
                    sv_opts.sampleWindowOffsetFrames = m_windowStartFrame;
                    sv_opts.externalOverview = ch_overview;
                    sv_opts.width = guikit::SizeMode::Stretch;
                    sv_opts.height = guikit::SizeMode::Stretch;

                    auto ch_scope = ui.IdScope(keel::as<keel::u64>(ch_idx));
                    const guikit::SignalViewResponse sres =
                        guikit::SignalView::Run(ui, ch_samples, sv_opts);
                    if (sres.cursorInsidePlot) {
                        any_hovered_plot = true;
                        hovered_resp = sres;
                    }
                }
            }
        }

        // Bottom Status Bar
        if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
            keel::Arena& arena = ui.GetArena();
            if (any_hovered_plot) {
                sb.Segment({
                    .text = ui.Format(
                        "t = {:.4f} s (#{}) · {:.1f} Hz · {:.1f} dBFS",
                        hovered_resp.cursorTimeSec,
                        hovered_resp.cursorSampleIndex + 1u,
                        keel::as<keel::f64>(hovered_resp.cursorFreqHz),
                        keel::as<keel::f64>(hovered_resp.cursorDbFs)
                    ),
                    .priority = 10
                });
            } else if (m_selection.active && m_selection.DurationSec() > 0.0) {
                sb.Segment({
                    .text = ui.Format(
                        "Sel [{:.3f} .. {:.3f} s] ({:.3f} s)",
                        m_selection.MinTimeSec(),
                        m_selection.MaxTimeSec(),
                        m_selection.DurationSec()
                    ),
                    .priority = 10
                });
            } else {
                sb.Segment({
                    .text = ui.Format(
                        "{:.3f} s · {} samples",
                        meta.duration_sec,
                        meta.total_frames
                    ),
                    .priority = 10
                });
            }

            sb.Separator();
            sb.Segment({
                .text = ui.Format(
                    "{:.0f} Hz · {} {}",
                    meta.sample_rate_hz,
                    total_channels,
                    total_channels == 1u ? "channel" : "channels"
                ),
                .priority = 7
            });

            if (!meta.encoding_label.empty()) {
                sb.Separator();
                sb.Segment({
                    .text = meta.encoding_label.as_ref(),
                    .priority = 6
                });
            }

            sb.Separator();
            sb.Segment({
                .text = formatBytes(inspect.self_meta.bytes, arena),
                .priority = 4
            });

            if (m_windowPending) {
                sb.Separator();
                sb.Segment({.text = "Streaming window...", .priority = 8});
            }

            sb.Spacer();
            if (!window_metrics_text.empty()) {
                sb.Segment({.text = window_metrics_text, .priority = -1});
            }
        }
    }
}

} // namespace numkit::ide
