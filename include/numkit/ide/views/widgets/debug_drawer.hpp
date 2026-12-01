#pragma once

#include <guikit/context.hpp>
#include <guikit/views/table.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/ref.h>
#include <keel/string.h>
#include <numkit/ide/engine_session.hpp>

namespace numkit::ide {

/// Debugger Call Stack and Watch Expressions drawer widget displayed when debugging or watching expressions.
class DebugDrawer {
public:
    void addWatch(keel::StringRef expr);
    [[nodiscard]] keel::ArrayRef<keel::String> watches() const noexcept { return m_watches; }

    void render(guikit::Context& ui, EngineSession& session);

private:
    keel::Array<keel::String> m_watches{};
    keel::String m_newWatchBuf{};
    guikit::TableViewState m_stackTableState{};
    guikit::TableViewState m_watchTableState{};
};

} // namespace numkit::ide
