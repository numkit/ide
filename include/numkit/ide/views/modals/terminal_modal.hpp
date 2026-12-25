#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/terminal_view.hpp>

namespace numkit::ide {

/// Modal (~82% viewport, expandable to fullscreen, with one-click pop-out to standalone `numkit_terminal` window)
/// hosting the shared `TerminalView`.
class TerminalModal {
public:
    using LocationClickCallback = TerminalConsoleWidget::LocationClickCallback;
    using BrowseVirtualCallback = WorkingDirBar::BrowseVirtualCallback;
    using CwdChangedCallback = WorkingDirBar::CwdChangedCallback;
    using PopOutCallback = keel::Function<void()>;

    TerminalModal() = default;

    /// Opens the Terminal modal.
    void open() noexcept;

    /// Closes the Terminal modal and resets fullscreen state.
    void close() noexcept;

    /// Renders the Terminal modal overlay when open.
    void render(
        guikit::Context& ui,
        EngineSession& session,
        WorkingDirBar& working_dir_bar,
        guikit::MainWindow* window = nullptr,
        LocationClickCallback on_location_click = {},
        BrowseVirtualCallback on_open_virtual_picker = {},
        CwdChangedCallback on_cwd_changed = {},
        bool external_modal_busy = false,
        PopOutCallback on_popout = {},
        keel::FunctionRef<void()> on_restart_engine = {},
        keel::FunctionRef<void(bool)> on_auto_execute_changed = {},
        bool allow_open_folder_shortcut = true
    );

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }
    [[nodiscard]] bool isFullscreen() const noexcept { return m_fullscreen; }
    void setFullscreen(bool fullscreen) noexcept { m_fullscreen = fullscreen; }

    [[nodiscard]] TerminalView& view() noexcept { return m_view; }
    [[nodiscard]] const TerminalView& view() const noexcept { return m_view; }

private:
    TerminalView m_view{};
    bool m_open = false;
    bool m_fullscreen = false;
    bool m_requestInitialFocus = false;
};

} // namespace numkit::ide
