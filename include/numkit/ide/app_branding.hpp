#pragma once

#include <keel/string.h>

namespace numkit::ide {

/// Ensures embedded NumKit IDE assets are registered into `guikit::Assets`
/// and returns the virtual asset path of the application icon (`"assets/numkit-icon.png"`).
[[nodiscard]] keel::StringRef appIconAssetPath() noexcept;

} // namespace numkit::ide
