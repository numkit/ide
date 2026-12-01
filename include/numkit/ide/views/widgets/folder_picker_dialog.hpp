#pragma once

#include <guikit/context.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>

namespace numkit::ide {

/// In-app modal directory chooser over `keel::fs_*` (used in Web/WASM virtual FS and as desktop fallback).
class FolderPickerDialog {
public:
    using SelectCallback = keel::Function<void(keel::StringRef selected_path)>;

    void open(keel::StringRef initial_dir);
    void close() noexcept { m_open = false; }
    [[nodiscard]] bool isOpen() const noexcept { return m_open; }

    void render(guikit::Context& ui, SelectCallback on_selected);

private:
    bool navigate(keel::StringRef dir_path);

    bool m_open = false;
    keel::String m_dir{};
    keel::String m_pathInput{};
    keel::String m_selectedPath{};
    keel::Array<keel::String> m_subdirs{};
    bool m_newDirMode = false;
    keel::String m_newDirName{};
    keel::String m_error{};
};

} // namespace numkit::ide
