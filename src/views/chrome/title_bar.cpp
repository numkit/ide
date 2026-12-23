#include <numkit/ide/views/chrome/title_bar.hpp>

#include <guikit/surfaces/header_bar.hpp>
#include <numkit/ide/app_branding.hpp>

namespace numkit::ide {

void TitleBar::render(
    guikit::Context& ui,
    guikit::MainWindow* window,
    const TitleBarParams& params
) const {
    keel::unused(params.window_title);
    const auto& host = ui.GetWindowHostService();
    const bool use_header_bar = (window != nullptr)
        ? window->IsCustomTitleBar()
        : (host.isCustomTitleBar && host.isCustomTitleBar());

    if (!use_header_bar) {
        return;
    }

    const keel::StringRef center_file = !params.active_document_title.empty()
        ? (params.active_document_dirty
            ? ui.Format("{} *", params.active_document_title)
            : params.active_document_title)
        : keel::StringRef{};

    if (auto hb = guikit::HeaderBar(ui, {
        .showWindowTitle = false,
        .centerTitle = false,
        .size = guikit::UiSize::Sm,
        .centerText = center_file,
        .logo = guikit::Icon::Mask(numkit::ide::appWordmarkMaskAssetPath()),
        .logoAspect = numkit::ide::kAppWordmarkAspect
    })) {
        keel::unused(hb);
    }
}

} // namespace numkit::ide
