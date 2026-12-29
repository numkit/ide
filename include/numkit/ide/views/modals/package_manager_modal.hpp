#pragma once

#include <guikit/app/main_window.hpp>
#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/smart_ptr.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/ide_host_capabilities.hpp>

namespace numkit::ide {

/// Cross-platform `.nkpkg` Package Manager modal (zero `#ifdef` — adapts file import via `IdeHostCapabilities`).
class PackageManagerModal {
public:
    using CatalogChangedCallback = keel::Function<void()>;

    PackageManagerModal() = default;
    ~PackageManagerModal() noexcept {
        if (m_alive) {
            *m_alive = false;
        }
    }

    void open(EngineSession& session);
    void close() noexcept;
    void refresh(EngineSession& session);

    /// Installs and loads a `.nkpkg` archive path directly (e.g. from drag-and-drop or file picker).
    void installArchiveFromPath(
        guikit::Context& ui,
        EngineSession& session,
        keel::StringRef archive_path,
        bool sync_packages_vfs,
        CatalogChangedCallback on_changed = {}
    );

    void render(
        guikit::Context& ui,
        EngineSession& session,
        guikit::MainWindow* window,
        const IdeHostCapabilities& host_caps,
        CatalogChangedCallback on_changed = {}
    );

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }

private:
    enum class FilterTab : keel::u8 {
        All = 0u,
        Installed = 1u,
        Available = 2u,
    };

    void dispatchPackageOp(
        guikit::Context& ui,
        EngineSession& session,
        WirePackageOp op,
        keel::StringRef target,
        bool sync_packages_vfs,
        CatalogChangedCallback on_changed
    );

    keel::Arc<bool> m_alive{keel::make_arc<bool>(true)};
    bool m_open = false;
    bool m_fullscreen = false;
    bool m_loadingCatalog = false;
    bool m_opBusy = false;
    FilterTab m_tab = FilterTab::All;
    keel::String m_busyTarget{};
    keel::String m_searchQuery{};
    keel::String m_hostPlatform{};
    keel::String m_statusMsg{};
    keel::String m_errorMsg{};
    keel::Array<WirePackageItem> m_packages{};
};

} // namespace numkit::ide
