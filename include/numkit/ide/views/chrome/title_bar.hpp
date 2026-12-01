#pragma once

#include <guikit/context.hpp>
#include <guikit/core/main_window.hpp>
#include <keel/core.h>
#include <keel/string.h>

namespace numkit::ide {

/// Parameters displayed in the CSD window title bar.
struct TitleBarParams {
    keel::StringRef window_title{"NumKit IDE"};
    keel::StringRef active_document_title{};
    bool active_document_dirty = false;
};

/// Client-side window title bar with left brand mark, centered active filename, draggable caption, and window controls.
class TitleBar {
public:
    void render(
        guikit::Context& ui,
        guikit::MainWindow* window,
        const TitleBarParams& params
    ) const;
};

} // namespace numkit::ide
