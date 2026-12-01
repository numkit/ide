@echo off
setlocal
cd /d "%~dp0.."

set "CONFIG=Release"
if /I "%~1"=="Debug" set "CONFIG=Debug"

set "BUILD_DIR=build"
set "ENGINE_DIR=..\numkit"
set "ENGINE_BUILD_DIR=%ENGINE_DIR%\build"

echo ========================================================
echo  NumKit Native IDE Build (%CONFIG%) - GuiKit Native + IPC
echo ========================================================

:: Stop running numkit_ide.exe if open so linker can overwrite it cleanly
taskkill /F /IM numkit_ide.exe >nul 2>&1

if not exist "%BUILD_DIR%\numkit_ide.sln" if not exist "%BUILD_DIR%\build.ninja" if not exist "%BUILD_DIR%\Makefile" (
    echo [INFO] Configuring CMake build directory ^(%BUILD_DIR%^)...
    cmake -B "%BUILD_DIR%" -S .
    if errorlevel 1 (
        echo [ERROR] CMake configuration failed!
        exit /b 1
    )
)

echo [INFO] Building numkit_ide (%CONFIG%)...
cmake --build "%BUILD_DIR%" --config %CONFIG% --target numkit_ide --parallel
if errorlevel 1 (
    echo [ERROR] Native IDE build failed!
    exit /b 1
)

:: Ensure out-of-process numkit.exe engine executable exists if sibling numkit repo is present
set "HAVE_ENGINE=0"
if exist "%ENGINE_BUILD_DIR%\%CONFIG%\numkit.exe" set "HAVE_ENGINE=1"
if exist "%ENGINE_BUILD_DIR%\Release\numkit.exe" set "HAVE_ENGINE=1"
if exist "%ENGINE_BUILD_DIR%\numkit.exe" set "HAVE_ENGINE=1"

if "%HAVE_ENGINE%"=="0" if exist "%ENGINE_DIR%\CMakeLists.txt" (
    echo [INFO] numkit.exe not found; building out-of-process engine ^(%CONFIG%^)...
    if not exist "%ENGINE_BUILD_DIR%\CMakeCache.txt" (
        cmake -B "%ENGINE_BUILD_DIR%" -S "%ENGINE_DIR%" -DFETCHCONTENT_SOURCE_DIR_KEEL_LINALG=""
        if errorlevel 1 (
            echo [ERROR] Engine CMake configuration failed!
            exit /b 1
        )
    )
    cmake --build "%ENGINE_BUILD_DIR%" --config %CONFIG% --target numkit_cli --parallel
    if errorlevel 1 (
        echo [ERROR] Engine numkit_cli build failed!
        exit /b 1
    )
)

echo.
echo ========================================================
echo  NumKit Native IDE build succeeded!
if exist "%BUILD_DIR%\%CONFIG%\numkit_ide.exe" (
    echo  IDE Binary:    %BUILD_DIR%\%CONFIG%\numkit_ide.exe
) else (
    echo  IDE Binary:    %BUILD_DIR%\numkit_ide.exe
)
if exist "%ENGINE_BUILD_DIR%\%CONFIG%\numkit.exe" (
    echo  Engine Binary: %ENGINE_BUILD_DIR%\%CONFIG%\numkit.exe
) else if exist "%ENGINE_BUILD_DIR%\Release\numkit.exe" (
    echo  Engine Binary: %ENGINE_BUILD_DIR%\Release\numkit.exe
) else if exist "%ENGINE_BUILD_DIR%\numkit.exe" (
    echo  Engine Binary: %ENGINE_BUILD_DIR%\numkit.exe
)
echo ========================================================
endlocal
