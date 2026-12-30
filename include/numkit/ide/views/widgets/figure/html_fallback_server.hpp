#pragma once

#include <guikit/plot/plot_types.hpp>
#include <keel/arena.h>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/ide_protocol.hpp>

namespace numkit::ide {

/// Localhost `127.0.0.1:0` token-authenticated browser fallback bridge for `uihtml`
/// activated only on hosts where no `guikit::IHtmlSurfaceProvider` runtime is available.
class HtmlFallbackServer {
public:
    HtmlFallbackServer();
    ~HtmlFallbackServer() noexcept;

    HtmlFallbackServer(const HtmlFallbackServer&) = delete;
    HtmlFallbackServer& operator=(const HtmlFallbackServer&) = delete;

    /// Synchronizes `uihtml` nodes in `scene` against the local HTTP bridge, populating
    /// `UiNodeView::url` with the token-scoped localhost browser URL (`arena`-allocated).
    void syncSceneAndInjectUrls(
        const FigureViewResponse& wire,
        guikit::plot::FigureSceneView& scene,
        keel::Arena& arena
    );

    /// Drains any incoming browser -> `.m` `HtmlEvent` / `HtmlDataChanged` payloads.
    void drainIncomingEvents(keel::Array<guikit::plot::UiEventPayload>& out_events);

private:
    struct Impl;
    keel::UniquePtr<Impl> m_impl{};
};

} // namespace numkit::ide
