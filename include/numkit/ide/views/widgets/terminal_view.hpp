#pragma once

#include <guikit/app/main_window.hpp>
#include <guikit/context.hpp>
#include <guikit/core/sizing.hpp>
#include <guikit/overlays/folder_picker_modal.hpp>
#include <guikit/style/state_color.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/function_ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>
#include <numkit/ide/views/widgets/terminal_console_widget.hpp>
#include <numkit/ide/views/widgets/working_dir_bar.hpp>

namespace numkit::ide {

/// Transcript filter preset displayed inside `TerminalView`'s toolbar.
enum class TerminalFilterMode : keel::u8 {
    All = 0u,
    CommandsOnly = 1u,
    ProblemsOnly = 2u,
};

/// Host-supplied chrome and action callbacks for `TerminalView` (shared between `TerminalModal` & `numkit_terminal`).
struct TerminalViewOptions {
    bool show_title_bar = true;
    bool bind_to_window = false;
    bool show_working_dir_bar = false;
    bool show_popout_button = false;
    bool show_fullscreen_button = false;
    bool show_close_button = false;
    bool is_fullscreen = false;
    bool show_disconnected_banner = true;
    bool external_modal_busy = false;
    bool allow_open_folder_shortcut = true;
    keel::StringRef window_metrics_text{};
    guikit::AxisSize width{guikit::SizeMode::Stretch};
    guikit::AxisSize height{guikit::SizeMode::Stretch};
    guikit::Border border{.width = 0.0f, .radius = 0.0f};
    WorkingDirBar* external_working_dir_bar = nullptr;
    guikit::MainWindow* window = nullptr;
    TerminalConsoleWidget::LocationClickCallback on_location_click{};
    WorkingDirBar::BrowseVirtualCallback on_open_virtual_picker{};
    WorkingDirBar::CwdChangedCallback on_cwd_changed{};
    keel::FunctionRef<void(bool)> on_auto_execute_changed{};
    keel::Function<void()> on_popout{};
    keel::Function<void()> on_toggle_fullscreen{};
    keel::Function<void()> on_close{};
    keel::FunctionRef<void()> on_restart_engine{};
};

/// Shared full-surface interactive `Terminal` view (zero host coupling: runs inside both `TerminalModal` and `numkit_terminal`).
class TerminalView {
public:
    TerminalView() = default;

    TerminalView(const TerminalView&) = delete;
    TerminalView& operator=(const TerminalView&) = delete;

    void render(
        guikit::Context& ui,
        EngineSession& session,
        const TerminalViewOptions& opts = {}
    );

    [[nodiscard]] bool isModalBusy() const noexcept {
        return m_ownedFolderPicker.IsOpen() || m_console.isSearchOpen();
    }

    [[nodiscard]] keel::String buildWindowTitle(const EngineSession& session) const;

    [[nodiscard]] TerminalFilterMode filterMode() const noexcept { return m_filterMode; }
    void setFilterMode(TerminalFilterMode mode) noexcept;

    [[nodiscard]] TerminalConsoleWidget& console() noexcept { return m_console; }
    [[nodiscard]] const TerminalConsoleWidget& console() const noexcept { return m_console; }

    [[nodiscard]] WorkingDirBar& ownedWorkingDirBar() noexcept { return m_ownedWdBar; }
    [[nodiscard]] const WorkingDirBar& ownedWorkingDirBar() const noexcept { return m_ownedWdBar; }

private:
    TerminalConsoleWidget m_console{};
    WorkingDirBar m_ownedWdBar{};
    guikit::FolderPickerModal m_ownedFolderPicker{};
    TerminalFilterMode m_filterMode = TerminalFilterMode::All;
    const guikit::ConsoleBuffer* m_cachedLineBuf = nullptr;
    keel::u64 m_cachedLineRev = 0u;
    keel::usize m_cachedTotalLines = 0u;
    TerminalFilterMode m_cachedFilterMode = TerminalFilterMode::All;
    keel::usize m_cachedVisibleLines = 0u;
    bool m_lineCountCacheValid = false;
};

} // namespace numkit::ide
