#include <numkit/ide/app_branding.hpp>

namespace numkit::ide {

namespace detail {
void registerEmbeddedAssets() noexcept;
} // namespace detail

keel::StringRef appIconAssetPath() noexcept {
    static bool registered = false;
    if (!registered) {
        detail::registerEmbeddedAssets();
        registered = true;
    }
    return "assets/numkit-icon.png";
}

} // namespace numkit::ide
