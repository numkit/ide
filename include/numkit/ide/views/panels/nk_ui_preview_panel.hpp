#pragma once

#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/hash_map.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Dockable preview panel replaying remote `.nk` `use("ui")` command trees over `NKIP`.
class NkUiPreviewPanel {
public:
    NkUiPreviewPanel() = default;
    ~NkUiPreviewPanel() noexcept = default;

    NkUiPreviewPanel(const NkUiPreviewPanel&) = delete;
    NkUiPreviewPanel& operator=(const NkUiPreviewPanel&) = delete;

    void render(guikit::Context& ui, EngineSession& session);
    void invokeCanvasSlice(keel::usize slice_idx, guikit::ICanvas& canvas, guikit::Rect bounds) const;

private:
    struct CanvasSlice {
        keel::usize begin = 0u;
        keel::usize end = 0u;
        keel::f64 virt_w = 0.0;
        keel::f64 virt_h = 0.0;
    };
    struct CanvasDim {
        keel::f64 w = 0.0;
        keel::f64 h = 0.0;
    };

    void renderCmdRange(
        guikit::Context& ui,
        EngineSession& session,
        keel::ArrayRef<WireNkUiCmd> cmds,
        keel::usize& io_idx
    );

    keel::u64 m_lastSyncedRev = 0u;
    keel::u64 m_lastToastRev = 0u;
    bool m_wasActive = false;
    keel::HashMap<keel::u64, keel::f64> m_localF64{};
    keel::HashMap<keel::u64, keel::String> m_localStr{};
    keel::HashMap<keel::u64, keel::f32> m_splitRatios{};
    keel::HashMap<keel::u64, CanvasDim> m_canvasDims{};
    keel::Array<CanvasSlice> m_frameCanvasSlices{};
    keel::ArrayRef<WireNkUiCmd> m_activeCmds{};
};

} // namespace numkit::ide
