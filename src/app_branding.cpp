#include <numkit/ide/app_branding.hpp>

namespace numkit::ide {

namespace detail {
void registerEmbeddedAssets() noexcept;
} // namespace detail

namespace {

void ensureAssetsRegistered() noexcept {
    static bool registered = false;
    if (!registered) {
        detail::registerEmbeddedAssets();
        registered = true;
    }
}

} // namespace

keel::StringRef appIconAssetPath() noexcept {
    ensureAssetsRegistered();
    return "assets/numkit-icon.png";
}

keel::StringRef appWordmarkMaskAssetPath() noexcept {
    ensureAssetsRegistered();
    return "assets/numkit-wordmark-mask.png";
}

} // namespace numkit::ide
