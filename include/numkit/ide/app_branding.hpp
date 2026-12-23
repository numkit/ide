#pragma once

#include <keel/string.h>

namespace numkit::ide {

/// Ensures embedded NumKit IDE assets are registered into `guikit::Assets`
/// and returns the virtual asset path of the application icon (`"assets/numkit-icon.png"`).
[[nodiscard]] keel::StringRef appIconAssetPath() noexcept;

/// Ensures embedded NumKit IDE assets are registered into `guikit::Assets`
/// and returns the virtual asset path of the monochrome header wordmark mask (`"assets/numkit-wordmark-mask.png"`).
[[nodiscard]] keel::StringRef appWordmarkMaskAssetPath() noexcept;

/// Natural width-to-height aspect ratio (`608 / 150`) of `appWordmarkMaskAssetPath()`.
inline constexpr keel::f32 kAppWordmarkAspect = 608.0f / 150.0f;

} // namespace numkit::ide
