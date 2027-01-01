cmake_minimum_required(VERSION 3.21)
project(numkit_ide VERSION 0.1.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(NUMKIT_WASM_LTO "Enable whole-program LTO and Binaryen wasm-opt for WebAssembly" OFF)
if(EMSCRIPTEN)
    set(CMAKE_POSITION_INDEPENDENT_CODE OFF)
    if(PROJECT_IS_TOP_LEVEL)
        add_compile_options(-fno-exceptions -msimd128 $<$<CONFIG:Release>:-Oz>)
        add_link_options(-fno-exceptions -msimd128)
        if(NUMKIT_WASM_LTO)
            add_compile_options($<$<CONFIG:Release>:-flto>)
            add_link_options($<$<CONFIG:Release>:-Oz> $<$<CONFIG:Release>:-flto>)
        else()
            add_link_options($<$<CONFIG:Release>:-O1>)
        endif()
    endif()
else()
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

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
set(KEEL_JSON_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_HTTP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(KEEL_NET_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GUIKIT_PLOT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_PLOT_INSTALL OFF CACHE BOOL "" FORCE)
set(GUIKIT_SIGNAL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_SIGNAL_INSTALL OFF CACHE BOOL "" FORCE)
set(GUIKIT_INSPECTOR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_INSPECTOR_INSTALL OFF CACHE BOOL "" FORCE)
if(EMSCRIPTEN)
    set(GUIKIT_INSPECTOR_WITH_AUDIODEVICE OFF CACHE BOOL "" FORCE)
endif()
set(GUIKIT_TEXT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_TEXT_USE_FREETYPE OFF CACHE BOOL "" FORCE)
set(GUIKIT_NATIVE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_NATIVE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GUIKIT_NATIVE_INSTALL OFF CACHE BOOL "" FORCE)
set(GUIKIT_WEBVIEW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GUIKIT_WEBVIEW_INSTALL OFF CACHE BOOL "" FORCE)

# ── 1. Keel Foundation & IPC (zero engine dependencies) ─────────────────────
foreach(_dep_spec IN ITEMS
    "keel|keel::keel|../../../keelcpp/keel|../../keelcpp/keel|https://github.com/keelcpp/keel.git|9a80ccd58a325f34098f501b5f8a45ed5cf779ee"
    "keel_compress|keel::compress|../../../keelcpp/compress|../../keelcpp/compress|https://github.com/keelcpp/compress.git|619ccd21306d6fb985cdc589a97aceb82b5df918"
    "keel_imagefile|keel::imagefile|../../../keelcpp/imagefile|../../keelcpp/imagefile|https://github.com/keelcpp/imagefile.git|50cc68bb790aba973f76ee252686eafb17b3e8a4"
    "keel_font|keel::font|../../../keelcpp/font|../../keelcpp/font|https://github.com/keelcpp/font.git|d3b246e863739a7c8dcea6bb0ecfa7b18c457582"
    "keel_ipc|keel::ipc|../../../keelcpp/ipc|../../keelcpp/ipc|https://github.com/keelcpp/ipc.git|ce9cdc8b7196b876b23e6cdb056ecf454462f252"
    "keel_json|keel::json|../../../keelcpp/json|../../keelcpp/json|https://github.com/keelcpp/json.git|main"
    "keel_http|keel::http|../../../keelcpp/http|../../keelcpp/http|https://github.com/keelcpp/http.git|main"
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
set(_NUMKIT_IDE_GK_SPECS
    "guikit|guikit::core|../../../guikit/bundle/guikit|../../guikit/bundle/guikit|../../guikit/guikit|https://github.com/guikit/guikit.git|3b44c3116e8f547ac742320bef49dbc1ed452fd0"
    "guikit_text|guikit::text|../../../guikit/bundle/text|../../guikit/bundle/text|../../guikit/text|https://github.com/guikit/text.git|71d75663344fefc41d72f0576abc63491c8d6676"
    "guikit_plot|guikit::plot|../../../guikit/bundle/plot|../../guikit/bundle/plot|../../guikit/plot|https://github.com/guikit/plot.git|d57041cc8adbf221a89225fbc3c125b44f742e4c"
    "guikit_signal|guikit::signal|../../../guikit/bundle/signal|../../guikit/bundle/signal|../../guikit/signal|https://github.com/guikit/signal.git|b530e2296ffba94aff6efb2073242fb1bbf611f5"
    "guikit_inspector|guikit::inspector|../../../guikit/bundle/inspector|../../guikit/bundle/inspector|../../guikit/inspector|https://github.com/guikit/inspector.git|main"
)
if(NUMKIT_IDE_BUILD_APP)
    list(APPEND _NUMKIT_IDE_GK_SPECS
        "guikit_gl|guikit::gl|../../../guikit/bundle/gl|../../guikit/bundle/gl|../../guikit/gl|https://github.com/guikit/gl.git|58d229061d1336456378fa03b5988af058cf96b3"
        "guikit_native|guikit::native|../../../guikit/bundle/native|../../guikit/bundle/native|../../guikit/native|https://github.com/guikit/native.git|ba74b906592fb3498abab40dfa9235f20536fc1b"
        "guikit_webview|guikit::webview|../../../guikit/bundle/webview|../../guikit/bundle/webview|../../guikit/webview|https://github.com/guikit/webview.git|9ce8f2839afff4f7eb683d8bff47054e39f15551"
    )
endif()

foreach(_gk_spec IN LISTS _NUMKIT_IDE_GK_SPECS)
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
    src/app_branding.cpp
    src/value_formatter.cpp
    src/matrix_serializer.cpp
    src/tile_cache.cpp
    src/engine_session.cpp
    src/engine_inspect_source.cpp
    src/ide_companion.cpp
    src/ide_host_capabilities.cpp
    src/ide_session_state.cpp
    src/views/chrome/title_bar.cpp
    src/views/chrome/ide_toolbar.cpp
    src/views/chrome/ide_status_bar.cpp
    src/views/widgets/working_dir_bar.cpp
    src/views/widgets/filesystem_tree_widget.cpp
    src/views/widgets/filesystem_view.cpp
    src/views/widgets/run_controls_bar.cpp
    src/views/widgets/matrix_grid_model.cpp
    src/views/widgets/matrix_grid_chrome.cpp
    src/views/widgets/matrix_grid_view.cpp
    src/views/widgets/var_table_columns.cpp
    src/views/widgets/workspace_table_widget.cpp
    src/views/widgets/struct_inspector_view.cpp
    src/views/widgets/signal_inspector_view.cpp
    src/views/widgets/inspector_view.cpp
    src/views/widgets/figure/html_fallback_server.cpp
    src/views/widgets/figure/engine_figure_host.cpp
    src/views/widgets/figure/figures_gallery_widget.cpp
    src/views/widgets/figure/figures_view.cpp
    src/views/widgets/terminal_console_widget.cpp
    src/views/widgets/terminal_view.cpp
    src/views/modals/filesystem_modal.cpp
    src/views/modals/inspector_modal.cpp
    src/views/modals/figures_modal.cpp
    src/views/modals/terminal_modal.cpp
    src/views/modals/examples_gallery_modal.cpp
    src/views/modals/package_manager_modal.cpp
    src/views/panels/filesystem_panel.cpp
    src/views/panels/workspace_panel.cpp
    src/views/panels/figures_panel.cpp
    src/views/panels/nk_ui_preview_panel.cpp
    src/views/panels/script_editor_panel.cpp
    src/views/panels/terminal_panel.cpp
    src/ide_app.cpp
)

add_library(numkit_ide_core STATIC ${NUMKIT_IDE_CORE_SOURCES})
add_library(numkit::ide_core ALIAS numkit_ide_core)

if(EMSCRIPTEN)
    target_compile_options(numkit_ide_core PRIVATE -fno-exceptions "$<$<CONFIG:Release>:-O2>")
endif()

guikit_embed_assets(numkit_ide_core
    ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/embed"
    VIRTUAL_PREFIX "assets"
    NAMESPACE "numkit::ide::detail"
    REGISTER_FUNCTION "registerEmbeddedAssets"
    NO_AUTO_REGISTER
)

target_compile_features(numkit_ide_core PUBLIC cxx_std_20)
target_include_directories(numkit_ide_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${NUMKIT_PROTOCOL_INCLUDE_DIR}>
)
target_link_libraries(numkit_ide_core
    PUBLIC
        guikit::core
        guikit::plot
        guikit::signal
        guikit::inspector
        keel::ipc
        keel::json
        keel::keel
    PRIVATE
        keel::http
)
if (TARGET keel::audiodevice AND NOT EMSCRIPTEN)
    target_link_libraries(numkit_ide_core PRIVATE keel::audiodevice)
    target_compile_definitions(numkit_ide_core PRIVATE NUMKIT_IDE_HAS_AUDIODEVICE=1)
endif()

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
    set(_NUMKIT_IDE_WIN32_ICON_RC "")
    if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/numkit.ico")
        enable_language(RC OPTIONAL)
        if(CMAKE_RC_COMPILER)
            file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
            configure_file(
                "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/numkit.ico"
                "${CMAKE_CURRENT_BINARY_DIR}/generated/numkit.ico"
                COPYONLY
            )
            set(_NUMKIT_IDE_WIN32_ICON_RC "${CMAKE_CURRENT_BINARY_DIR}/generated/numkit_app_icon.rc")
            configure_file(
                "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/numkit_app_icon.rc.in"
                "${_NUMKIT_IDE_WIN32_ICON_RC}"
                COPYONLY
            )
            set_source_files_properties("${_NUMKIT_IDE_WIN32_ICON_RC}" PROPERTIES
                OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/generated/numkit.ico"
            )
        endif()
    endif()

    function(_numkit_ide_configure_gui_target _tgt)
        if(WIN32 AND NOT EMSCRIPTEN)
            set_target_properties(${_tgt} PROPERTIES WIN32_EXECUTABLE ON)
            if(MSVC)
                target_link_options(${_tgt} PRIVATE /ENTRY:mainCRTStartup)
            endif()
        endif()
    endfunction()

    add_executable(numkit_ide apps/numkit_ide/main.cpp ${_NUMKIT_IDE_WIN32_ICON_RC})
    _numkit_ide_configure_gui_target(numkit_ide)
    target_link_libraries(numkit_ide
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
            guikit::webview
    )
    if(EMSCRIPTEN)
        file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html" _NUMKIT_IDE_SHELL_HTML)
        file(TO_CMAKE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/web/ide_vfs_pre.js" _NUMKIT_IDE_VFS_PRE_JS)
        set_target_properties(numkit_ide PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
            SUFFIX ".html"
        )
        target_compile_options(numkit_ide PRIVATE -fno-exceptions "$<$<CONFIG:Release>:-O2>")
        set(_NUMKIT_IDE_WASM_LINK_OPT "$<$<CONFIG:Release>:-O1>")
        if(NUMKIT_WASM_LTO)
            set(_NUMKIT_IDE_WASM_LINK_OPT "$<$<CONFIG:Release>:-O2>" "$<$<CONFIG:Release>:-flto>")
        endif()
        target_link_options(numkit_ide PRIVATE
            ${_NUMKIT_IDE_WASM_LINK_OPT}
            "$<$<CONFIG:Release>:-Wl,--strip-all>"
            "-sASSERTIONS=0"
            # Emscripten 7.0.1 LTO can materialize fputc.o inside libc.a after archive scan.
            "-Wl,-u,__get_tp"
            "-Wl,-u,emscripten_futex_wake"
            "-sSTACK_SIZE=2097152"
            "-Wl,--stack-first"
            "-sALLOW_MEMORY_GROWTH=1"
            "-sINITIAL_MEMORY=67108864"
            "-sMAX_WEBGL_VERSION=2"
            "-sMIN_WEBGL_VERSION=2"
            "-sEXIT_RUNTIME=0"
            "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']"
            "-sEXPORTED_RUNTIME_METHODS=['UTF8ToString','HEAPU8']"
            "-lidbfs.js"
            "--pre-js" "${_NUMKIT_IDE_VFS_PRE_JS}"
            "--shell-file" "${_NUMKIT_IDE_SHELL_HTML}"
        )
        set_property(TARGET numkit_ide APPEND PROPERTY LINK_DEPENDS
            "${_NUMKIT_IDE_VFS_PRE_JS}"
            "${_NUMKIT_IDE_SHELL_HTML}"
        )
    endif()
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

    if(NOT EMSCRIPTEN)
    # ── 5b. Standalone Executable: numkit_workspace ─────────────────────────
    add_executable(numkit_workspace apps/numkit_workspace/main.cpp ${_NUMKIT_IDE_WIN32_ICON_RC})
    _numkit_ide_configure_gui_target(numkit_workspace)
    target_link_libraries(numkit_workspace
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
    )
    guikit_enforce_guidelines(numkit_workspace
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

    # ── 5c. Standalone Executable: numkit_figures ───────────────────────────
    add_executable(numkit_figures apps/numkit_figures/main.cpp ${_NUMKIT_IDE_WIN32_ICON_RC})
    _numkit_ide_configure_gui_target(numkit_figures)
    target_link_libraries(numkit_figures
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
            guikit::webview
    )
    guikit_enforce_guidelines(numkit_figures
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

    # ── 5d. Standalone Executable: numkit_filesystem ────────────────────────
    add_executable(numkit_filesystem apps/numkit_filesystem/main.cpp ${_NUMKIT_IDE_WIN32_ICON_RC})
    _numkit_ide_configure_gui_target(numkit_filesystem)
    target_link_libraries(numkit_filesystem
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
    )
    guikit_enforce_guidelines(numkit_filesystem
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

    # ── 5e. Standalone Executable: numkit_terminal ──────────────────────────
    add_executable(numkit_terminal apps/numkit_terminal/main.cpp ${_NUMKIT_IDE_WIN32_ICON_RC})
    _numkit_ide_configure_gui_target(numkit_terminal)
    target_link_libraries(numkit_terminal
        PRIVATE
            numkit_ide_core
            guikit::native
            guikit::text
    )
    guikit_enforce_guidelines(numkit_terminal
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
endif()

# ── 6. Headless UI + IPC End-to-End Tests ───────────────────────────────────
if(NUMKIT_IDE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(test_ide tests/test_ide.cpp)
    target_link_libraries(test_ide
        PRIVATE
            numkit_ide_core
            guikit::core
            keel::http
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
    if(MSVC)
        target_link_options(test_ide PRIVATE /STACK:4194304)
    endif()
    add_test(NAME test_ide COMMAND test_ide)
endif()

if(EMSCRIPTEN AND PROJECT_IS_TOP_LEVEL)
    function(_numkit_ide_finalize_emscripten_tree _dir)
        get_property(_dir_opts DIRECTORY "${_dir}" PROPERTY COMPILE_OPTIONS)
        if(_dir_opts)
            list(REMOVE_ITEM _dir_opts "-fPIC")
            set_property(DIRECTORY "${_dir}" PROPERTY COMPILE_OPTIONS "${_dir_opts}")
        endif()
        get_property(_tgts DIRECTORY "${_dir}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(_tgt IN LISTS _tgts)
            get_property(_ttype TARGET "${_tgt}" PROPERTY TYPE)
            get_property(_is_imp TARGET "${_tgt}" PROPERTY IMPORTED)
            if(_is_imp OR _ttype STREQUAL "INTERFACE_LIBRARY" OR _ttype STREQUAL "UTILITY")
                continue()
            endif()
            set_property(TARGET "${_tgt}" PROPERTY POSITION_INDEPENDENT_CODE OFF)
            get_property(_t_opts TARGET "${_tgt}" PROPERTY COMPILE_OPTIONS)
            if(_t_opts)
                list(REMOVE_ITEM _t_opts "-fPIC")
                set_property(TARGET "${_tgt}" PROPERTY COMPILE_OPTIONS "${_t_opts}")
            endif()
        endforeach()
        get_property(_subdirs DIRECTORY "${_dir}" PROPERTY SUBDIRECTORIES)
        foreach(_sub IN LISTS _subdirs)
            _numkit_ide_finalize_emscripten_tree("${_sub}")
        endforeach()
    endfunction()
    _numkit_ide_finalize_emscripten_tree("${CMAKE_CURRENT_SOURCE_DIR}")
endif()
