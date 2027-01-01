#include <numkit/ide/views/modals/package_manager_modal.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/backend/system_dialogs.hpp>
#include <guikit/display/empty_state.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/scroll_area.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/toast.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <numkit/ide/views/modals/modal_surface_host.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] constexpr char asciiLowerPkg(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? keel::as<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] bool containsIgnoreCasePkg(keel::StringRef haystack, keel::StringRef needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    const keel::usize limit = haystack.size() - needle.size();
    for (keel::usize i = 0u; i <= limit; ++i) {
        bool match = true;
        for (keel::usize k = 0u; k < needle.size(); ++k) {
            if (asciiLowerPkg(haystack[i + k]) != asciiLowerPkg(needle[k])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

[[nodiscard]] keel::String formatPkgBytes(keel::u64 bytes) {
    if (bytes == 0ULL) return {};
    if (bytes < 1024ULL) return keel::format("{} B", bytes);
    if (bytes < 1024ULL * 1024ULL) {
        return keel::format("{:.1f} KB", keel::as<keel::f64>(bytes) / 1024.0);
    }
    return keel::format("{:.1f} MB", keel::as<keel::f64>(bytes) / (1024.0 * 1024.0));
}

} // namespace

void PackageManagerModal::open(EngineSession& session) {
    m_open = true;
    m_errorMsg.clear();
    m_statusMsg.clear();
    refresh(session);
}

void PackageManagerModal::close() noexcept {
    m_open = false;
    m_fullscreen = false;
}

void PackageManagerModal::refresh(EngineSession& session) {
    if (!session.isConnected()) {
        m_loadingCatalog = false;
        m_errorMsg = keel::String::from("Engine is not connected.");
        return;
    }
    m_loadingCatalog = true;
    m_errorMsg.clear();
    keel::Arc<bool> alive = m_alive;
    PackageManagerModal* self = this;

    const keel::u32 req_id = session.requestPackagesCatalog(
        /*include_resources=*/false,
        [alive, self](keel::u32, PackagesCatalogResponse resp) {
            if (!*alive) return;
            self->m_loadingCatalog = false;
            if (!resp.ok) {
                self->m_errorMsg = resp.error_msg.empty()
                    ? keel::String::from("Failed to load package catalog.")
                    : resp.error_msg.clone();
                return;
            }
            self->m_hostPlatform = keel::move(resp.host_platform);
            self->m_modulesDir = keel::move(resp.modules_dir);
            self->m_packages = keel::move(resp.packages);
        }
    );
    if (req_id == 0u) {
        m_loadingCatalog = false;
        m_errorMsg = keel::String::from("Unable to request package catalog.");
    }
}

keel::String PackageManagerModal::resolvedModulesDir() const {
    if (!m_modulesDir.empty()) {
        return keel::path_normalize(m_modulesDir.as_ref());
    }
    if (auto hd = keel::fs_home_dir(); hd.is_ok() && !hd.value().empty()) {
        return keel::path_normalize(keel::path_join(hd.value().as_ref(), ".numkit", "modules").as_ref());
    }
    return keel::String::from("/home/user/.numkit/modules");
}

keel::String PackageManagerModal::resolvedPackageDir(keel::StringRef package_name) const {
    keel::String base = resolvedModulesDir();
    if (package_name.empty()) {
        return base;
    }
    return keel::path_normalize(keel::path_join(base.as_ref(), package_name).as_ref());
}

void PackageManagerModal::dispatchPackageOp(
    guikit::Context& ui,
    EngineSession& session,
    WirePackageOp op,
    keel::StringRef target,
    bool sync_packages_vfs,
    CatalogChangedCallback on_changed
) {
    if (!session.isConnected() || m_opBusy || target.empty()) {
        return;
    }
    m_opBusy = true;
    m_busyTarget = keel::String::from(target);
    m_errorMsg.clear();
    m_statusMsg.clear();

    PackageOpRequest req;
    req.op = op;
    req.target = keel::String::from(target);

    keel::Arc<bool> alive = m_alive;
    PackageManagerModal* self = this;
    EngineSession* sess_ptr = &session;
    guikit::Context* ui_ptr = &ui;

    const keel::u32 req_id = session.executePackageOp(
        req,
        [alive, self, sess_ptr, ui_ptr, on_changed = keel::move(on_changed)](keel::u32, PackageOpResponse resp) {
            if (!*alive) return;
            self->m_opBusy = false;
            self->m_busyTarget.clear();
            if (resp.ok) {
                self->m_statusMsg = resp.status_msg.clone();
                guikit::SyncVirtualFilesystem(*ui_ptr);
                if (!resp.status_msg.empty()) {
                    keel::discard(guikit::ShowToast(*ui_ptr, {
                        .title = "Package Manager",
                        .message = ui_ptr->AllocString(resp.status_msg.as_ref()),
                        .variant = guikit::UiVariant::Success,
                        .duration = 2.8f
                    }));
                }
                self->refresh(*sess_ptr);
                if (on_changed) {
                    on_changed();
                }
            } else {
                self->m_errorMsg = resp.error_msg.empty()
                    ? keel::String::from("Package operation failed.")
                    : resp.error_msg.clone();
                keel::discard(guikit::ShowToast(*ui_ptr, {
                    .title = "Package Error",
                    .message = ui_ptr->AllocString(self->m_errorMsg.as_ref()),
                    .variant = guikit::UiVariant::Danger,
                    .duration = 4.0f
                }));
            }
            ui_ptr->RequestRepaint(2);
        },
        sync_packages_vfs
    );

    if (req_id == 0u) {
        m_opBusy = false;
        m_busyTarget.clear();
        m_errorMsg = keel::String::from("Failed to dispatch package operation.");
    }
}

void PackageManagerModal::installArchiveFromPath(
    guikit::Context& ui,
    EngineSession& session,
    keel::StringRef archive_path,
    bool sync_packages_vfs,
    CatalogChangedCallback on_changed
) {
    dispatchPackageOp(ui, session, WirePackageOp::InstallAndLoad, archive_path, sync_packages_vfs, keel::move(on_changed));
}

void PackageManagerModal::render(
    guikit::Context& ui,
    EngineSession& session,
    guikit::MainWindow* window,
    const IdeHostCapabilities& host_caps,
    CatalogChangedCallback on_changed,
    BrowseDirectoryCallback on_browse_dir,
    EvacuateDirectoryCallback on_evacuate_dir
) {
    const ModalSurfaceFrame frame = prepareModalSurfaceFrame(
        ui, m_open, m_fullscreen, m_opBusy
    );
    const bool was_open = m_open;
    keel::String pending_browse_dir{};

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
                .title = "Package Manager",
                .icon = guikit::Icon::Settings(),
                .bind_to_window = false,
                .show_fullscreen_button = true,
                .is_fullscreen = m_fullscreen,
                .show_close_button = true,
                .on_toggle_fullscreen = toggle_fs_fn,
                .on_close = close_fn
            });

            // Toolbar: tabs + search + Install from .nkpkg + Refresh
            if (auto top_bar = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(14.0f, 10.0f),
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.surface}
            })) {
                if (auto row1 = guikit::Row(ui, {
                    .gap = 6.0f,
                    .align = guikit::Alignment::Center,
                    .width = guikit::SizeMode::Stretch
                })) {
                    auto tabBtn = [&](keel::StringRef label, FilterTab tab) {
                        const bool active = (m_tab == tab);
                        if (guikit::Button(ui, {
                            .text = label,
                            .size = guikit::UiSize::Sm,
                            .style = active ? guikit::ButtonStyle::Solid : guikit::ButtonStyle::Soft,
                            .variant = active ? guikit::UiVariant::Primary : guikit::UiVariant::Default
                        })) {
                            m_tab = tab;
                        }
                    };
                    tabBtn("All", FilterTab::All);
                    tabBtn("Installed", FilterTab::Installed);
                    tabBtn("Available", FilterTab::Available);

                    if (!m_hostPlatform.empty()) {
                        keel::discard(guikit::Tag(ui, ui.Format("Target: {}", m_hostPlatform), {
                            .size = guikit::UiSize::Sm,
                            .variant = guikit::UiVariant::Info
                        }));
                    }

                    guikit::Spacer(ui);

                    if (on_browse_dir) {
                        const keel::String mods_dir = resolvedModulesDir();
                        if (guikit::Button(ui, {
                            .icon = guikit::Icon::Folder(),
                            .square = true,
                            .tooltip = ui.Format("Open packages folder in Filesystem ({})", mods_dir),
                            .disabled = m_opBusy || mods_dir.empty(),
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Soft
                        })) {
                            keel::discard(keel::fs_create_dirs(mods_dir.as_ref()));
                            pending_browse_dir = mods_dir.clone();
                        }
                    }

                    if (host_caps.native_file_dialogs || host_caps.virtual_file_transfer) {
                        if (guikit::Button(ui, {
                            .text = "Install from .nkpkg...",
                            .icon = guikit::Icon::Download(),
                            .disabled = m_opBusy || !session.isConnected(),
                            .size = guikit::UiSize::Sm,
                            .style = guikit::ButtonStyle::Soft,
                            .variant = guikit::UiVariant::Primary
                        })) {
                            const guikit::FileDialogFilter filters[2] = {
                                {.name = "NumKit Package (.nkpkg)", .pattern = "*.nkpkg"},
                                {.name = "All Files", .pattern = "*.*"}
                            };
                            if (host_caps.native_file_dialogs) {
                                const auto& host = ui.GetWindowHostService();
                                guikit::FileDialogOptions fopts;
                                fopts.kind = guikit::FileDialogKind::OpenFile;
                                fopts.title = "Install NumKit Package (.nkpkg)";
                                fopts.defaultPath = session.cwd();
                                fopts.filters = keel::ArrayRef<guikit::FileDialogFilter>(filters, 2u);
                                if (host.showFileDialog) {
                                    const guikit::FileDialogResult sel = guikit::ShowOpenFileDialog(ui, fopts);
                                    if (sel.accepted && !sel.paths.empty()) {
                                        installArchiveFromPath(ui, session, sel.paths[0u].as_ref(), false, keel::move(on_changed));
                                    }
                                } else if (window != nullptr) {
                                    const guikit::FileDialogResult sel = window->ShowFileDialog(fopts);
                                    if (sel.accepted && !sel.paths.empty()) {
                                        installArchiveFromPath(ui, session, sel.paths[0u].as_ref(), false, keel::move(on_changed));
                                    }
                                }
                            } else if (host_caps.virtual_file_transfer) {
                                keel::String staging_dir;
                                if (auto hd = keel::fs_home_dir(); hd.is_ok() && !hd.value().empty()) {
                                    staging_dir = keel::path_normalize(
                                        keel::path_join(hd.value().as_ref(), ".numkit", ".staging").as_ref()
                                    );
                                } else {
                                    staging_dir = keel::String::from("/home/user/.numkit/.staging");
                                }
                                keel::discard(keel::fs_create_dirs(staging_dir.as_ref()));
                                keel::Arc<bool> alive = m_alive;
                                PackageManagerModal* self = this;
                                EngineSession* sess_ptr = &session;
                                guikit::Context* ui_ptr = &ui;
                                CatalogChangedCallback changed_cb = keel::move(on_changed);
                                guikit::ImportVirtualFilesAsync(
                                    ui,
                                    staging_dir.as_ref(),
                                    keel::ArrayRef<guikit::FileDialogFilter>(filters, 2u),
                                    false,
                                    [alive, self, sess_ptr, ui_ptr, changed_cb = keel::move(changed_cb)](guikit::FileDialogResult res) mutable {
                                        if (!*alive || !res.accepted || res.paths.empty()) {
                                            return;
                                        }
                                        sess_ptr->notifyLocalVfsMutated(/*include_packages=*/true);
                                        self->installArchiveFromPath(
                                            *ui_ptr,
                                            *sess_ptr,
                                            res.paths[0u].as_ref(),
                                            /*sync_packages_vfs=*/true,
                                            keel::move(changed_cb)
                                        );
                                        ui_ptr->RequestRepaint(2);
                                    }
                                );
                            }
                        }
                    }

                    if (guikit::Button(ui, {
                        .text = "Refresh",
                        .icon = guikit::Icon::Refresh(),
                        .disabled = m_loadingCatalog || m_opBusy,
                        .size = guikit::UiSize::Sm,
                        .style = guikit::ButtonStyle::Soft
                    })) {
                        refresh(session);
                    }
                }

                keel::discard(guikit::InputField(ui, m_searchQuery, {
                    .placeholder = "Search packages by name or description...",
                    .prefix = {guikit::Icon::Search()},
                    .blurOnSubmit = false,
                    .showPlaceholderWhenFocused = true,
                    .clearable = true,
                    .size = guikit::UiSize::Sm,
                    .width = guikit::SizeMode::Stretch
                }));
            }

            guikit::Separator(ui);

            if (!m_errorMsg.empty() || !m_statusMsg.empty()) {
                if (auto banner = guikit::Box(ui, {
                    .padding = guikit::Padding::Symmetric(14.0f, 8.0f),
                    .width = guikit::SizeMode::Stretch
                })) {
                    if (!m_errorMsg.empty()) {
                        guikit::Text(ui, m_errorMsg.as_ref(), {.variant = guikit::UiVariant::Danger});
                    } else {
                        guikit::Text(ui, m_statusMsg.as_ref(), {.variant = guikit::UiVariant::Success});
                    }
                }
            }

            if (auto list_scroll = guikit::ScrollArea(ui, {
                .gap = 8.0f,
                .padding = guikit::Padding::All(14.0f),
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch
            })) {
                keel::usize visible_count = 0u;
                for (keel::usize i = 0u; i < m_packages.size(); ++i) {
                    const WirePackageItem& pkg = m_packages[i];
                    if (m_tab == FilterTab::Installed && !pkg.is_installed && !pkg.is_static_builtin) {
                        continue;
                    }
                    if (m_tab == FilterTab::Available && pkg.is_installed && !pkg.is_static_builtin) {
                        continue;
                    }
                    if (!m_searchQuery.empty() &&
                        !containsIgnoreCasePkg(pkg.name.as_ref(), m_searchQuery.as_ref()) &&
                        !containsIgnoreCasePkg(pkg.description.as_ref(), m_searchQuery.as_ref())) {
                        continue;
                    }
                    ++visible_count;

                    ui.PushId(keel::as<keel::i32>(i));
                    if (auto card = guikit::Card(ui, {
                        .direction = guikit::FlexDirection::Row,
                        .gap = 12.0f,
                        .padding = guikit::Padding::Symmetric(14.0f, 10.0f),
                        .align = guikit::Alignment::Center,
                        .width = guikit::SizeMode::Stretch,
                        .height = guikit::SizeMode::Fit
                    })) {
                        if (auto col = guikit::Box(ui, {
                            .direction = guikit::FlexDirection::Column,
                            .gap = 4.0f,
                            .width = guikit::SizeMode::Stretch,
                            .height = guikit::SizeMode::Fit,
                            .clipChildren = true
                        })) {
                            if (auto hdr = guikit::Row(ui, {
                                .gap = 6.0f,
                                .align = guikit::Alignment::Center,
                                .width = guikit::SizeMode::Fit,
                                .flexGrow = 0.0f
                            })) {
                                guikit::Text(ui, pkg.name.as_ref());
                                const keel::StringRef ver = !pkg.installed_version.empty()
                                    ? pkg.installed_version.as_ref()
                                    : pkg.version.as_ref();
                                if (!ver.empty()) {
                                    keel::discard(guikit::Tag(ui, ver, {.size = guikit::UiSize::Xs}));
                                }
                                if (!pkg.platform.empty()) {
                                    keel::discard(guikit::Tag(ui, pkg.platform.as_ref(), {
                                        .size = guikit::UiSize::Xs,
                                        .variant = guikit::UiVariant::Info
                                    }));
                                }
                                if (pkg.is_official) {
                                    keel::discard(guikit::Tag(ui, "Official", {
                                        .size = guikit::UiSize::Xs,
                                        .variant = guikit::UiVariant::Primary
                                    }));
                                }
                                const bool has_disk_bundle = pkg.is_installed && (!pkg.is_static_builtin || !pkg.installed_version.empty());
                                if (pkg.is_static_builtin) {
                                    keel::discard(guikit::Tag(ui, "Built-in", {
                                        .size = guikit::UiSize::Xs,
                                        .variant = guikit::UiVariant::Success
                                    }));
                                }
                                if (pkg.is_loaded && !pkg.is_static_builtin) {
                                    keel::discard(guikit::Tag(ui, "Loaded", {
                                        .size = guikit::UiSize::Xs,
                                        .variant = guikit::UiVariant::Success
                                    }));
                                } else if (has_disk_bundle) {
                                    keel::discard(guikit::Tag(ui, pkg.is_static_builtin ? "Docs Cached" : "Installed", {
                                        .size = guikit::UiSize::Xs,
                                        .variant = guikit::UiVariant::Primary
                                    }));
                                }
                                if (!has_disk_bundle && pkg.archive_bytes > 0ULL) {
                                    const keel::String sz = formatPkgBytes(pkg.archive_bytes);
                                    keel::discard(guikit::Tag(ui, sz.as_ref(), {.size = guikit::UiSize::Xs}));
                                }
                            }
                            if (!pkg.description.empty()) {
                                guikit::Text(ui, pkg.description.as_ref(), {
                                    .variant = guikit::UiVariant::Muted
                                });
                            }
                        }

                        if (auto actions = guikit::Row(ui, {
                            .gap = 6.0f,
                            .align = guikit::Alignment::Center,
                            .width = guikit::SizeMode::Fit,
                            .flexGrow = 0.0f
                        })) {
                            const bool row_busy = m_opBusy && (m_busyTarget == pkg.name);
                            const bool has_disk_install = pkg.is_installed && (!pkg.is_static_builtin || !pkg.installed_version.empty());

                            if (!has_disk_install && (!pkg.is_static_builtin || pkg.archive_bytes > 0ULL)) {
                                const keel::StringRef btn_label = row_busy
                                    ? keel::StringRef("Installing...")
                                    : (pkg.is_static_builtin ? keel::StringRef("Fetch Docs/Examples") : keel::StringRef("Install & Load"));
                                if (guikit::Button(ui, {
                                    .text = btn_label,
                                    .icon = guikit::Icon::Download(),
                                    .disabled = m_opBusy || !session.isConnected(),
                                    .size = guikit::UiSize::Sm,
                                    .style = guikit::ButtonStyle::Solid,
                                    .variant = guikit::UiVariant::Primary
                                })) {
                                    dispatchPackageOp(ui, session, WirePackageOp::InstallAndLoad, pkg.name.as_ref(), false, keel::move(on_changed));
                                }
                            } else if (!pkg.is_loaded) {
                                if (guikit::Button(ui, {
                                    .text = row_busy ? "Loading..." : "Load",
                                    .icon = guikit::Icon::Play(),
                                    .disabled = m_opBusy || !session.isConnected(),
                                    .size = guikit::UiSize::Sm,
                                    .style = guikit::ButtonStyle::Solid,
                                    .variant = guikit::UiVariant::Primary
                                })) {
                                    dispatchPackageOp(ui, session, WirePackageOp::Load, pkg.name.as_ref(), false, keel::move(on_changed));
                                }
                            }

                            if (has_disk_install) {
                                const keel::String pkg_dir = resolvedPackageDir(pkg.name.as_ref());
                                if (on_browse_dir) {
                                    if (guikit::Button(ui, {
                                        .text = "Browse",
                                        .icon = guikit::Icon::Folder(),
                                        .tooltip = ui.Format("Open package folder in Filesystem ({})", pkg_dir),
                                        .disabled = m_opBusy || !keel::fs_is_dir(pkg_dir.as_ref()),
                                        .size = guikit::UiSize::Sm,
                                        .style = guikit::ButtonStyle::Soft
                                    })) {
                                        pending_browse_dir = pkg_dir.clone();
                                    }
                                }
                                if (guikit::Button(ui, {
                                    .text = "Remove",
                                    .icon = guikit::Icon::Trash(),
                                    .disabled = m_opBusy || !session.isConnected(),
                                    .size = guikit::UiSize::Sm,
                                    .style = guikit::ButtonStyle::Soft,
                                    .variant = guikit::UiVariant::Danger
                                })) {
                                    if (!session.cwd().empty() && !pkg_dir.empty() &&
                                        guikit::IsPathWithinBoundary(session.cwd(), pkg_dir.as_ref())) {
                                        keel::String base_home = !ui.GetVirtualFsRootBoundary().empty()
                                            ? keel::path_normalize(ui.GetVirtualFsRootBoundary())
                                            : (keel::fs_home_dir().is_ok()
                                                ? keel::path_normalize(keel::fs_home_dir().value().as_ref())
                                                : keel::String{});
                                        keel::String safe_dir{};
                                        if (!base_home.empty()) {
                                            const keel::String proj = keel::path_normalize(
                                                keel::path_join(base_home.as_ref(), "projects").as_ref()
                                            );
                                            if (keel::fs_is_dir(proj.as_ref()) &&
                                                !guikit::IsPathWithinBoundary(proj.as_ref(), pkg_dir.as_ref())) {
                                                safe_dir = proj.clone();
                                            }
                                        }
                                        if (safe_dir.empty()) {
                                            const keel::String mods = resolvedModulesDir();
                                            if (!mods.empty() && keel::fs_is_dir(mods.as_ref()) &&
                                                !guikit::IsPathWithinBoundary(mods.as_ref(), pkg_dir.as_ref())) {
                                                safe_dir = mods.clone();
                                            }
                                        }
                                        if (safe_dir.empty() && !base_home.empty() &&
                                            keel::fs_is_dir(base_home.as_ref()) &&
                                            !guikit::IsPathWithinBoundary(base_home.as_ref(), pkg_dir.as_ref())) {
                                            safe_dir = base_home.clone();
                                        }
                                        if (!safe_dir.empty()) {
                                            if (on_evacuate_dir) {
                                                on_evacuate_dir(safe_dir.as_ref());
                                            } else {
                                                keel::discard(session.setCwd(safe_dir.as_ref()));
                                            }
                                        }
                                    }
                                    dispatchPackageOp(ui, session, WirePackageOp::Remove, pkg.name.as_ref(), false, keel::move(on_changed));
                                }
                            }
                        }
                    }
                    ui.PopId();
                }

                if (visible_count == 0u) {
                    guikit::EmptyState(ui, {
                        .title = m_loadingCatalog ? "Loading packages..." : "No packages match filter",
                        .description = m_loadingCatalog
                            ? "Querying installed packages and active registry."
                            : "Switch tabs or install a portable .nkpkg file.",
                        .icon = guikit::Icon::Settings()
                    });
                }
            }
        }
    }

    finalizeModalSurfaceFrame(ui, frame);
    if (!pending_browse_dir.empty()) {
        close();
        if (on_browse_dir) {
            on_browse_dir(pending_browse_dir.as_ref());
        }
        ui.RequestRepaint(2);
    } else if (was_open && !m_open) {
        close();
    }
}

} // namespace numkit::ide
