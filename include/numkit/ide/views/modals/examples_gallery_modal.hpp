#pragma once

#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Cross-platform modal gallery displaying domain & package examples with on-demand `.nkpkg` download.
class ExamplesGalleryModal {
public:
    using ExampleOpenedCallback = keel::Function<void(keel::StringRef opened_file_path)>;

    ExamplesGalleryModal() = default;
    ~ExamplesGalleryModal() noexcept {
        if (m_alive) {
            *m_alive = false;
        }
    }

    void open(EngineSession& session);
    void close() noexcept;
    void refresh(EngineSession& session);

    void render(
        guikit::Context& ui,
        EngineSession& session,
        ExampleOpenedCallback on_example_opened
    );

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }

private:
    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    bool m_open = false;
    bool m_fullscreen = false;
    bool m_loadingCatalog = false;
    bool m_openingExample = false;
    keel::String m_openingKey{};
    keel::String m_searchQuery{};
    keel::String m_selectedDomain{};
    keel::String m_errorMsg{};
    keel::String m_pendingOpenedFile{};
    keel::Array<WireExampleItem> m_examples{};
    keel::Array<keel::String> m_domains{};
};

} // namespace numkit::ide
