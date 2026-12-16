cmake_minimum_required(VERSION 3.21)
project(numkit_ide VERSION 0.1.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(MSVC)
    add_compile_options(/utf-8 /Zc:__cplusplus /MP)
endif()

option(NUMKIT_IDE_BUILD_APP "Build the numkit_ide desktop/WASM executable" ON)
option(NUMKIT_IDE_BUILD_TESTS "Build numkit_ide headless UI + IPC tests" ${PROJECT_IS_TOP_LEVEL})
option(NUMKIT_IDE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors on numkit_ide targets" ON)

if(NUMKIT_IDE_BUILD_TESTS)
    enable_testing()
endif()

include(FetchContent)

# Keep subproject tests/examples disabled so our build and CTest stay focused.
set(KEEL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_COMPRESS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_IMAGEFILE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_FONT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_IPC_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GUIKIT_TEXT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_TEXT_USE_FREETYPE OFF CACHE BOOL "" FORCE)
set(GUIKIT_NATIVE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_NATIVE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GUIKIT_NATIVE_INSTALL OFF CACHE BOOL "" FORCE)

# ── 1. Keel Foundation & IPC (zero engine dependencies) ─────────────────────
foreach(_dep_spec IN ITEMS
    "keel|keel::keel|../../../keelcpp/keel|../../keelcpp/keel|https://github.com/keelcpp/keel.git|db60e336f83ea45ff9e6c70bf604c9810551119a"
    "keel_compress|keel::compress|../../../keelcpp/compress|../../keelcpp/compress|https://github.com/keelcpp/compress.git|2e821b082a5b7694d65714ae9118f0d7594fbdc8"
    "keel_imagefile|keel::imagefile|../../../keelcpp/imagefile|../../keelcpp/imagefile|https://github.com/keelcpp/imagefile.git|f4db3f1bf8706300c9f9fe278de0bcc8db267cf7"
    "keel_font|keel::font|../../../keelcpp/font|../../keelcpp/font|https://github.com/keelcpp/font.git|d3b246e863739a7c8dcea6bb0ecfa7b18c457582"
    "keel_ipc|keel::ipc|../../../keelcpp/ipc|../../keelcpp/ipc|https://github.com/keelcpp/ipc.git|68a0011ed0329f004dbb88cd6750f71e8fbacc72"
)
    string(REPLACE "|" ";" _parts "${_dep_spec}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _target)
    list(GET _parts 2 _bundle_rel)
    list(GET _parts 3 _plain_rel)
    list(GET _parts 4 _git_url)
    list(GET _parts 5 _git_tag)

    if(NOT TARGET "${_target}")
        get_filename_component(_bundle_abs "${CMAKE_CURRENT_SOURCE_DIR}/${_bundle_rel}" ABSOLUTE)
        get_filename_component(_plain_abs "${CMAKE_CURRENT_SOURCE_DIR}/${_plain_rel}" ABSOLUTE)
        if(EXISTS "${_bundle_abs}/CMakeLists.txt")
            message(STATUS "numkit/ide: using local ${_name} from ${_bundle_abs}")
            add_subdirectory("${_bundle_abs}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/${_name}" EXCLUDE_FROM_ALL)
        elseif(EXISTS "${_plain_abs}/CMakeLists.txt")
            message(STATUS "numkit/ide: using local ${_name} from ${_plain_abs}")
            add_subdirectory("${_plain_abs}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/${_name}" EXCLUDE_FROM_ALL)
        else()
            FetchContent_Declare(${_name} GIT_REPOSITORY "${_git_url}" GIT_TAG "${_git_tag}")
            FetchContent_MakeAvailable(${_name})
        endif()
    endif()
endforeach()

# ── 2. GuiKit Core, Text & Native Backends (text must precede native!) ──────
foreach(_gk_spec IN ITEMS
    "guikit|guikit::core|../../../guikit/bundle/guikit|../../guikit/bundle/guikit|../../guikit/guikit|https://github.com/guikit/guikit.git|1d826d55e2e60b4ff64e00f9ae879c6ce7d96e4e"
    "guikit_text|guikit::text|../../../guikit/bundle/text|../../guikit/bundle/text|../../guikit/text|https://github.com/guikit/text.git|71d75663344fefc41d72f0576abc63491c8d6676"
    "guikit_native|guikit::native|../../../guikit/bundle/native|../../guikit/bundle/native|../../guikit/native|https://github.com/guikit/native.git|d20127b5e825d04f7682ecbd16b09af99c828ad9"
)
    string(REPLACE "|" ";" _parts "${_gk_spec}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _target)
    list(GET _parts 2 _super_rel)
    list(GET _parts 3 _bundle_rel)
    list(GET _parts 4 _plain_rel)
    list(GET _parts 5 _git_url)
    list(GET _parts 6 _git_tag)

    if(NOT TARGET "${_target}")
        get_filename_component(_super_abs "${CMAKE_CURRENT_SOURCE_DIR}/${_super_rel}" ABSOLUTE)
        get_filename_component(_bundle_abs "${CMAKE_CURRENT_SOURCE_DIR}/${_bundle_rel}" ABSOLUTE)
        get_filename_component(_plain_abs "${CMAKE_CURRENT_SOURCE_DIR}/${_plain_rel}" ABSOLUTE)
        if(EXISTS "${_super_abs}/CMakeLists.txt")
            message(STATUS "numkit/ide: using local ${_name} from ${_super_abs}")
            add_subdirectory("${_super_abs}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/${_name}" EXCLUDE_FROM_ALL)
        elseif(EXISTS "${_bundle_abs}/CMakeLists.txt")
            message(STATUS "numkit/ide: using local ${_name} from ${_bundle_abs}")
            add_subdirectory("${_bundle_abs}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/${_name}" EXCLUDE_FROM_ALL)
        elseif(EXISTS "${_plain_abs}/CMakeLists.txt")
            message(STATUS "numkit/ide: using local ${_name} from ${_plain_abs}")
            add_subdirectory("${_plain_abs}" "${CMAKE_CURRENT_BINARY_DIR}/_deps/${_name}" EXCLUDE_FROM_ALL)
        else()
            FetchContent_Declare(${_name} GIT_REPOSITORY "${_git_url}" GIT_TAG "${_git_tag}")
            FetchContent_MakeAvailable(${_name})
        endif()
    endif()
endforeach()

# ── 3. Pure Engine-Free Binary Protocol Header (ide_protocol.hpp) ─────────
get_filename_component(_LOCAL_IDE_INC "${CMAKE_CURRENT_SOURCE_DIR}/include" ABSOLUTE)
if(EXISTS "${_LOCAL_IDE_INC}/numkit/ide/ide_protocol.hpp")
    set(NUMKIT_PROTOCOL_INCLUDE_DIR "${_LOCAL_IDE_INC}" CACHE PATH "Directory containing numkit/ide/ide_protocol.hpp" FORCE)
else()
    message(FATAL_ERROR "numkit/ide/ide_protocol.hpp not found under ${_LOCAL_IDE_INC}")
endif()

# ── 4. Library: numkit_ide_core ─────────────────────────────────────────────
set(NUMKIT_IDE_CORE_SOURCES
    src/value_formatter.cpp
    src/matrix_serializer.cpp
    src/tile_cache.cpp
    src/engine_session.cpp
    src/ide_companion.cpp
    src/ide_session_state.cpp
    src/views/chrome/title_bar.cpp
    src/views/chrome/ide_toolbar.cpp
    src/views/chrome/ide_status_bar.cpp
    src/views/widgets/folder_picker_dialog.cpp
    src/views/widgets/working_dir_bar.cpp
    src/views/widgets/files_view.cpp
    src/views/widgets/run_controls_bar.cpp
    src/views/widgets/matrix_grid_model.cpp
    src/views/widgets/matrix_grid_chrome.cpp
    src/views/widgets/matrix_grid_view.cpp
    src/views/widgets/var_table_columns.cpp
    src/views/widgets/workspace_table_widget.cpp
    src/views/widgets/struct_inspector_view.cpp
    src/views/widgets/variable_inspector_view.cpp
    src/views/widgets/figure/tick_engine.cpp
    src/views/widgets/figure/axes_layout.cpp
    src/views/widgets/figure/marker_painter.cpp
    src/views/widgets/figure/cartesian_2d_renderer.cpp
    src/views/widgets/figure/statistical_renderer.cpp
    src/views/widgets/figure/matrix_contour_renderer.cpp
    src/views/widgets/figure/polar_renderer.cpp
    src/views/widgets/figure/surface_3d_renderer.cpp
    src/views/widgets/figure/figure_toolbar.cpp
    src/views/widgets/figure/figures_gallery_widget.cpp
    src/views/widgets/figure/figure_view.cpp
    src/views/panels/current_folder_panel.cpp
    src/views/panels/files_panel.cpp
    src/views/panels/workspace_panel.cpp
    src/views/panels/figures_panel.cpp
    src/views/panels/script_editor_panel.cpp
    src/views/panels/inspector_panel.cpp
    src/views/panels/figure_panel.cpp
    src/views/panels/command_panel.cpp
    src/ide_app.cpp
)

add_library(numkit_ide_core STATIC ${NUMKIT_IDE_CORE_SOURCES})
add_library(numkit::ide_core ALIAS numkit_ide_core)

target_compile_features(numkit_ide_core PUBLIC cxx_std_20)
target_include_directories(numkit_ide_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${NUMKIT_PROTOCOL_INCLUDE_DIR}>
)
target_link_libraries(numkit_ide_core
    PUBLIC
        guikit::core
        keel::ipc
        keel::keel
)

guikit_enforce_guidelines(numkit_ide_core
    SCOPE ALL
    BAN_RAW_INTS ALL
    BAN_RAW_FLOATS ALL
    BAN_PLATFORM_MACROS ALL
    ALLOW_STDEXCEPT OFF
    ALLOW_STDEXCEPT_IN_HEADERS OFF
    WARNINGS ON
    WARNINGS_AS_ERRORS ${NUMKIT_IDE_WARNINGS_AS_ERRORS}
    HEADERS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include"
    STANDALONE_HEADERS ${NUMKIT_IDE_BUILD_TESTS}
    TEST_NAME numkit_ide_header_purity
    ALLOWED_INCLUDE_ROOTS
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${NUMKIT_PROTOCOL_INCLUDE_DIR}"
    ALLOWED_ANGLE_PREFIXES "keel/" "numkit/ide/" "guikit/"
    FORBID_HEADERS
        "numkit/core/engine.hpp"
        "numkit/core/standard_engine.hpp"
        "numkit/value/value.hpp"
)

# ── 5. Executable: numkit_ide ───────────────────────────────────────────────
if(NUMKIT_IDE_BUILD_APP)
    add_executable(numkit_ide apps/numkit_ide/main.cpp)
    target_link_libraries(numkit_ide
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
    )
    guikit_enforce_guidelines(numkit_ide
        SCOPE ALL
        BAN_RAW_INTS ALL
        BAN_RAW_FLOATS ALL
        BAN_PLATFORM_MACROS ALL
        ALLOW_STDEXCEPT OFF
        ALLOW_STDEXCEPT_IN_HEADERS OFF
        WARNINGS ON
        WARNINGS_AS_ERRORS ${NUMKIT_IDE_WARNINGS_AS_ERRORS}
        ALLOWED_INCLUDE_ROOTS
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${NUMKIT_PROTOCOL_INCLUDE_DIR}"
        ALLOWED_ANGLE_PREFIXES "keel/" "numkit/ide/" "guikit/"
        FORBID_HEADERS
            "numkit/core/engine.hpp"
            "numkit/core/standard_engine.hpp"
            "numkit/value/value.hpp"
    )

    # ── 5b. Standalone Executable: numkit_inspector ─────────────────────────
    add_executable(numkit_inspector apps/numkit_inspector/main.cpp)
    target_link_libraries(numkit_inspector
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
    )
    guikit_enforce_guidelines(numkit_inspector
        SCOPE ALL
        BAN_RAW_INTS ALL
        BAN_RAW_FLOATS ALL
        BAN_PLATFORM_MACROS ALL
        ALLOW_STDEXCEPT OFF
        ALLOW_STDEXCEPT_IN_HEADERS OFF
        WARNINGS ON
        WARNINGS_AS_ERRORS ${NUMKIT_IDE_WARNINGS_AS_ERRORS}
        ALLOWED_INCLUDE_ROOTS
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${NUMKIT_PROTOCOL_INCLUDE_DIR}"
        ALLOWED_ANGLE_PREFIXES "keel/" "numkit/ide/" "guikit/"
        FORBID_HEADERS
            "numkit/core/engine.hpp"
            "numkit/core/standard_engine.hpp"
            "numkit/value/value.hpp"
    )

    # ── 5c. Standalone Executable: numkit_figure ────────────────────────────
    add_executable(numkit_figure apps/numkit_figure/main.cpp)
    target_link_libraries(numkit_figure
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
    )
    guikit_enforce_guidelines(numkit_figure
        SCOPE ALL
        BAN_RAW_INTS ALL
        BAN_RAW_FLOATS ALL
        BAN_PLATFORM_MACROS ALL
        ALLOW_STDEXCEPT OFF
        ALLOW_STDEXCEPT_IN_HEADERS OFF
        WARNINGS ON
        WARNINGS_AS_ERRORS ${NUMKIT_IDE_WARNINGS_AS_ERRORS}
        ALLOWED_INCLUDE_ROOTS
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${NUMKIT_PROTOCOL_INCLUDE_DIR}"
        ALLOWED_ANGLE_PREFIXES "keel/" "numkit/ide/" "guikit/"
        FORBID_HEADERS
            "numkit/core/engine.hpp"
            "numkit/core/standard_engine.hpp"
            "numkit/value/value.hpp"
    )

    # ── 5d. Standalone Executable: numkit_files ─────────────────────────────
    add_executable(numkit_files apps/numkit_files/main.cpp)
    target_link_libraries(numkit_files
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
    )
    guikit_enforce_guidelines(numkit_files
        SCOPE ALL
        BAN_RAW_INTS ALL
        BAN_RAW_FLOATS ALL
        BAN_PLATFORM_MACROS ALL
        ALLOW_STDEXCEPT OFF
        ALLOW_STDEXCEPT_IN_HEADERS OFF
        WARNINGS ON
        WARNINGS_AS_ERRORS ${NUMKIT_IDE_WARNINGS_AS_ERRORS}
        ALLOWED_INCLUDE_ROOTS
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${NUMKIT_PROTOCOL_INCLUDE_DIR}"
        ALLOWED_ANGLE_PREFIXES "keel/" "numkit/ide/" "guikit/"
        FORBID_HEADERS
            "numkit/core/engine.hpp"
            "numkit/core/standard_engine.hpp"
            "numkit/value/value.hpp"
    )
endif()

# ── 6. Headless UI + IPC End-to-End Tests ───────────────────────────────────
if(NUMKIT_IDE_BUILD_TESTS)
    add_executable(test_ide tests/test_ide.cpp)
    target_link_libraries(test_ide
        PRIVATE
            numkit_ide_core
            guikit::core
            keel::ipc
    )
    guikit_enforce_guidelines(test_ide
        SCOPE ALL
        BAN_RAW_INTS ALL
        BAN_RAW_FLOATS ALL
        BAN_PLATFORM_MACROS ALL
        ALLOW_STDEXCEPT OFF
        ALLOW_STDEXCEPT_IN_HEADERS OFF
        WARNINGS ON
        WARNINGS_AS_ERRORS ${NUMKIT_IDE_WARNINGS_AS_ERRORS}
        ALLOWED_INCLUDE_ROOTS
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${NUMKIT_PROTOCOL_INCLUDE_DIR}"
        ALLOWED_ANGLE_PREFIXES "keel/" "numkit/ide/" "guikit/"
        FORBID_HEADERS
            "numkit/core/engine.hpp"
            "numkit/core/standard_engine.hpp"
            "numkit/value/value.hpp"
    )
    add_test(NAME test_ide COMMAND test_ide)
endif()
