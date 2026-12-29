#include <numkit/ide/views/modals/examples_gallery_modal.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/empty_state.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/scroll_area.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/layout/wrap.hpp>
#include <guikit/overlays/toast.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/algo.h>
#include <keel/format.h>
#include <numkit/ide/views/modals/modal_surface_host.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] constexpr char asciiLowerEx(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? keel::as<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] bool containsIgnoreCaseEx(keel::StringRef haystack, keel::StringRef needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    const keel::usize limit = haystack.size() - needle.size();
    for (keel::usize i = 0u; i <= limit; ++i) {
        bool match = true;
        for (keel::usize k = 0u; k < needle.size(); ++k) {
            if (asciiLowerEx(haystack[i + k]) != asciiLowerEx(needle[k])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

[[nodiscard]] keel::String formatSizeCompact(keel::u64 bytes) {
    if (bytes == 0ULL) return {};
    if (bytes < 1024ULL) {
        return keel::format("{} B", bytes);
    }
    if (bytes < 1024ULL * 1024ULL) {
        const keel::f64 kb = keel::as<keel::f64>(bytes) / 1024.0;
        return keel::format("{:.1f} KB", kb);
    }
    const keel::f64 mb = keel::as<keel::f64>(bytes) / (1024.0 * 1024.0);
    return keel::format("{:.1f} MB", mb);
}

} // namespace

void ExamplesGalleryModal::open(EngineSession& session) {
    m_open = true;
    m_errorMsg.clear();
    refresh(session);
}

void ExamplesGalleryModal::close() noexcept {
    m_open = false;
    m_fullscreen = false;
    m_openingExample = false;
    m_openingKey.clear();
}

void ExamplesGalleryModal::refresh(EngineSession& session) {
    if (!session.isConnected()) {
        m_loadingCatalog = false;
        m_errorMsg = keel::String::from("Engine is not connected.");
        return;
    }
    m_loadingCatalog = true;
    m_errorMsg.clear();
    keel::Arc<bool> alive = m_alive;
    ExamplesGalleryModal* self = this;

    const keel::u32 req_id = session.requestPackagesCatalog(
        /*include_resources=*/true,
        [alive, self](keel::u32, PackagesCatalogResponse resp) {
            if (!*alive) return;
            self->m_loadingCatalog = false;
            if (!resp.ok) {
                self->m_errorMsg = resp.error_msg.empty()
                    ? keel::String::from("Failed to load examples catalog.")
                    : resp.error_msg.clone();
                return;
            }
            self->m_examples = keel::move(resp.examples);
            self->m_domains.clear();
            for (keel::usize i = 0u; i < self->m_examples.size(); ++i) {
                const keel::StringRef dom = self->m_examples[i].domain.as_ref();
                if (dom.empty()) continue;
                bool seen = false;
                for (keel::usize k = 0u; k < self->m_domains.size(); ++k) {
                    if (self->m_domains[k].as_ref() == dom) {
                        seen = true;
                        break;
                    }
                }
                if (!seen) {
                    self->m_domains.push_back(keel::String::from(dom));
                }
            }
            keel::sort(self->m_domains.begin(), self->m_domains.end());
        }
    );
    if (req_id == 0u) {
        m_loadingCatalog = false;
        m_errorMsg = keel::String::from("Unable to request examples catalog.");
    }
}

void ExamplesGalleryModal::render(
    guikit::Context& ui,
    EngineSession& session,
    ExampleOpenedCallback on_example_opened
) {
    if (!m_pendingOpenedFile.empty()) {
        const keel::String opened = keel::move(m_pendingOpenedFile);
        m_pendingOpenedFile.clear();
        close();
        if (on_example_opened) {
            on_example_opened(opened.as_ref());
        }
        ui.RequestRepaint(2);
    }

    const ModalSurfaceFrame frame = prepareModalSurfaceFrame(
        ui, m_open, m_fullscreen, m_openingExample
    );
    const bool was_open = m_open;

    if (auto modal = guikit::Modal(ui, m_open, frame.modal_opts)) {
        const guikit::ThemePalette& pal = ui.GetTheme().palette;

        if (auto shell = guikit::Card(ui, {
            .gap = 0.0f,
            .padding = guikit::Padding::All(0.0f),
            .width = frame.width,
            .height = frame.height,
            .border = frame.border,
            .surface = guikit::SurfaceRole::Window,
            .clipChildren = true
        })) {
            auto toggle_fs_fn = [this]() { m_fullscreen = !m_fullscreen; };
            auto close_fn = [&modal]() { modal.Close(); };
            renderIdeSurfaceHeaderBar(ui, IdeSurfaceHeaderOptions{
                .title = "Examples Gallery",
                .icon = guikit::Icon::LineChart(),
                .bind_to_window = false,
                .show_fullscreen_button = true,
                .is_fullscreen = m_fullscreen,
                .show_close_button = true,
                .on_toggle_fullscreen = toggle_fs_fn,
                .on_close = close_fn
            });

            // Search & refresh toolbar
            if (auto top_bar = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(14.0f, 10.0f),
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.surface}
            })) {
                if (auto search_row = guikit::Row(ui, {
                    .gap = 8.0f,
                    .align = guikit::Alignment::Center,
                    .width = guikit::SizeMode::Stretch
                })) {
                    keel::discard(guikit::InputField(ui, m_searchQuery, {
                        .placeholder = "Filter examples by title, file, or domain...",
                        .prefix = {guikit::Icon::Search()},
                        .blurOnSubmit = false,
                        .showPlaceholderWhenFocused = true,
                        .clearable = true,
                        .size = guikit::UiSize::Sm,
                        .width = guikit::SizeMode::Stretch
                    }));

                    if (guikit::Button(ui, {
                        .text = "Refresh",
                        .icon = guikit::Icon::Refresh(),
                        .disabled = m_loadingCatalog || m_openingExample,
                        .size = guikit::UiSize::Sm,
                        .style = guikit::ButtonStyle::Soft
                    })) {
                        refresh(session);
                    }
                }

                if (!m_domains.empty()) {
                    if (auto pills = guikit::Wrap(ui, {
                        .gap = 6.0f,
                        .runGap = 6.0f,
                        .width = guikit::SizeMode::Stretch
                    })) {
                        if (guikit::Button(ui, {
                            .text = "All Domains",
                            .size = guikit::UiSize::Xs,
                            .style = m_selectedDomain.empty() ? guikit::ButtonStyle::Solid : guikit::ButtonStyle::Soft,
                            .variant = m_selectedDomain.empty() ? guikit::UiVariant::Primary : guikit::UiVariant::Default
                        })) {
                            m_selectedDomain.clear();
                        }
                        for (keel::usize i = 0u; i < m_domains.size(); ++i) {
                            const keel::StringRef dom = m_domains[i].as_ref();
                            const bool active = (m_selectedDomain.as_ref() == dom);
                            ui.PushId(keel::as<keel::i32>(i));
                            if (guikit::Button(ui, {
                                .text = dom,
                                .size = guikit::UiSize::Xs,
                                .style = active ? guikit::ButtonStyle::Solid : guikit::ButtonStyle::Soft,
                                .variant = active ? guikit::UiVariant::Primary : guikit::UiVariant::Default
                            })) {
                                m_selectedDomain = keel::String::from(dom);
                            }
                            ui.PopId();
                        }
                    }
                }
            }

            guikit::Separator(ui);

            if (!m_errorMsg.empty()) {
                if (auto err_box = guikit::Box(ui, {
                    .padding = guikit::Padding::Symmetric(14.0f, 8.0f),
                    .width = guikit::SizeMode::Stretch
                })) {
                    guikit::Text(ui, m_errorMsg.as_ref(), {.variant = guikit::UiVariant::Danger});
                }
            }

            if (auto list_scroll = guikit::ScrollArea(ui, {
                .gap = 8.0f,
                .padding = guikit::Padding::All(14.0f),
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            })) {
                keel::usize visible_count = 0u;
                for (keel::usize i = 0u; i < m_examples.size(); ++i) {
                    const WireExampleItem& ex = m_examples[i];
                    if (!m_selectedDomain.empty() && ex.domain != m_selectedDomain) {
                        continue;
                    }
                    if (!m_searchQuery.empty() &&
                        !containsIgnoreCaseEx(ex.title.as_ref(), m_searchQuery.as_ref()) &&
                        !containsIgnoreCaseEx(ex.rel_path.as_ref(), m_searchQuery.as_ref()) &&
                        !containsIgnoreCaseEx(ex.domain.as_ref(), m_searchQuery.as_ref()) &&
                        !containsIgnoreCaseEx(ex.package_name.as_ref(), m_searchQuery.as_ref())) {
                        continue;
                    }
                    ++visible_count;

                    ui.PushId(keel::as<keel::i32>(i));
                    if (auto item_card = guikit::Card(ui, {
                        .direction = guikit::FlexDirection::Row,
                        .gap = 12.0f,
                        .padding = guikit::Padding::Symmetric(14.0f, 10.0f),
                        .align = guikit::Alignment::Center,
                        .width = guikit::SizeMode::Stretch,
                        .height = guikit::SizeMode::Fit
                    })) {
                        if (auto meta_col = guikit::Column(ui, {
                            .gap = 4.0f,
                            .width = guikit::SizeMode::Stretch
                        })) {
                            if (auto title_row = guikit::Row(ui, {
                                .gap = 8.0f,
                                .align = guikit::Alignment::Center
                            })) {
                                guikit::Text(ui, ex.title.as_ref());
                                keel::discard(guikit::Tag(ui, ex.domain.as_ref(), {
                                    .size = guikit::UiSize::Xs,
                                    .variant = guikit::UiVariant::Primary
                                }));
                                if (ex.is_installed) {
                                    keel::discard(guikit::Tag(ui, "Cached", {
                                        .size = guikit::UiSize::Xs,
                                        .variant = guikit::UiVariant::Success
                                    }));
                                } else {
                                    const keel::String sz = formatSizeCompact(ex.archive_bytes);
                                    const keel::String badge = sz.empty()
                                        ? keel::String::from("On-demand")
                                        : keel::format("On-demand ({})", sz);
                                    keel::discard(guikit::Tag(ui, badge.as_ref(), {
                                        .size = guikit::UiSize::Xs,
                                        .variant = guikit::UiVariant::Info
                                    }));
                                }
                            }
                            guikit::Text(
                                ui,
                                ui.Format("{} / {}", ex.package_name, ex.rel_path),
                                {.variant = guikit::UiVariant::Muted}
                            );
                        }

                        const keel::String key = keel::format("{}:{}", ex.package_name, ex.rel_path);
                        const bool this_busy = m_openingExample && (m_openingKey == key);
                        if (guikit::Button(ui, {
                            .text = this_busy ? "Loading..." : "Open Example",
                            .icon = ex.is_installed ? guikit::Icon::Edit() : guikit::Icon::Download(),
                            .disabled = m_openingExample || !session.isConnected(),
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Solid,
                            .variant = guikit::UiVariant::Primary
                        })) {
                            m_openingExample = true;
                            m_openingKey = key.clone();
                            m_errorMsg.clear();

                            PackageOpRequest oreq;
                            oreq.op = WirePackageOp::OpenExample;
                            oreq.target = ex.package_name.clone();
                            oreq.secondary_arg = ex.rel_path.clone();
                            oreq.workspace_root = !session.cwd().empty()
                                ? keel::String::from(session.cwd())
                                : keel::String{};

                            keel::Arc<bool> alive = m_alive;
                            ExamplesGalleryModal* self = this;
                            guikit::Context* ui_ptr = &ui;
                            const keel::u32 oid = session.executePackageOp(
                                oreq,
                                [alive, self, ui_ptr](keel::u32, PackageOpResponse oresp) {
                                    if (!*alive) return;
                                    self->m_openingExample = false;
                                    self->m_openingKey.clear();
                                    if (oresp.ok && !oresp.opened_file_path.empty()) {
                                        self->m_pendingOpenedFile = oresp.opened_file_path.clone();
                                    } else {
                                        self->m_errorMsg = oresp.error_msg.empty()
                                            ? keel::String::from("Failed to open example.")
                                            : oresp.error_msg.clone();
                                    }
                                    ui_ptr->RequestRepaint(2);
                                }
                            );
                            if (oid == 0u) {
                                m_openingExample = false;
                                m_openingKey.clear();
                                m_errorMsg = keel::String::from("Failed to send OpenExample request.");
                            }
                        }
                    }
                    ui.PopId();
                }

                if (visible_count == 0u) {
                    guikit::EmptyState(ui, {
                        .title = m_loadingCatalog ? "Loading examples catalog..." : "No matching examples",
                        .description = m_loadingCatalog
                            ? "Querying available domain bundles and installed packages."
                            : "Try clearing the search query or switching domain filters.",
                        .icon = guikit::Icon::LineChart()
                    });
                }
            }
        }
    }

    finalizeModalSurfaceFrame(ui, frame);
    if (was_open && !m_open) {
        close();
    }
}

} // namespace numkit::ide
