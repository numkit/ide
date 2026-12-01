#include <numkit/ide/views/chrome/title_bar.hpp>

#include <guikit/display/heading.hpp>
#include <guikit/surfaces/header_bar.hpp>

namespace numkit::ide {

void TitleBar::render(
    guikit::Context& ui,
    guikit::MainWindow* window,
    const TitleBarParams& params
) const {
    const auto& host = ui.GetWindowHostService();
    const bool use_header_bar = (window != nullptr)
        ? window->IsCustomTitleBar()
        : (host.isCustomTitleBar && host.isCustomTitleBar());

    if (!use_header_bar) {
        return;
    }

    const keel::StringRef window_title = (window != nullptr)
        ? window->GetTitle()
        : params.window_title;

    const keel::StringRef center_file = !params.active_document_title.empty()
        ? (params.active_document_dirty
            ? ui.Format("{} *", params.active_document_title)
            : params.active_document_title)
        : keel::StringRef{};

    if (auto hb = guikit::HeaderBar(ui, {
        .title = center_file.empty() ? window_title : center_file,
        .icon = center_file.empty() ? guikit::Icon::Flash() : guikit::Icon{},
        .centerTitle = true,
        .size = guikit::UiSize::Sm
    })) {
        if (!center_file.empty()) {
            guikit::Heading(ui, {
                .label = window_title,
                .icon = guikit::Icon::Flash(),
                .level = guikit::HeadingLevel::H6,
                .width = guikit::SizeMode::Fit
            });
        }
        hb.Spacer();
    }
}

} // namespace numkit::ide
