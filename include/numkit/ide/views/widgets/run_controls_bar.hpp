#pragma once

#include <guikit/context.hpp>
#include <keel/core.h>
#include <keel/function.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Callbacks dispatched by `RunControlsBar` when the user triggers file or execution actions.
struct RunControlsCallbacks {
    keel::Function<void()> on_new_script{};
    keel::Function<void()> on_save{};
    keel::Function<void()> on_save_as{};
    keel::Function<void()> on_run{};
    keel::Function<void()> on_run_section{};
    keel::Function<void()> on_stop{};
    keel::Function<void()> on_restart{};
};

/// Icon-only toolbar controls split into two stable groups: `[New Save SaveAs] | [Run RunSection Stop]`.
class RunControlsBar {
public:
    void render(
        guikit::Context& ui,
        const EngineSession& session,
        bool has_active_doc,
        bool can_save,
        const RunControlsCallbacks& cb
    );

    [[nodiscard]] guikit::Id newButtonId() const noexcept { return m_newId; }
    [[nodiscard]] guikit::Id saveButtonId() const noexcept { return m_saveId; }
    [[nodiscard]] guikit::Id saveAsButtonId() const noexcept { return m_saveAsId; }
    [[nodiscard]] guikit::Id runButtonId() const noexcept { return m_runId; }
    [[nodiscard]] guikit::Id runSectionButtonId() const noexcept { return m_runSectionId; }
    [[nodiscard]] guikit::Id stopButtonId() const noexcept { return m_stopId; }
    [[nodiscard]] guikit::Id restartButtonId() const noexcept { return m_restartId; }

private:
    guikit::Id m_newId{};
    guikit::Id m_saveId{};
    guikit::Id m_saveAsId{};
    guikit::Id m_runId{};
    guikit::Id m_runSectionId{};
    guikit::Id m_stopId{};
    guikit::Id m_restartId{};
};

} // namespace numkit::ide
