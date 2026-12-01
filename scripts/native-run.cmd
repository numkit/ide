@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0.."

set "ROOT_DIR=%CD%"
set "CONFIG=Release"
set "EXTRA_ARGS="
if /I "%~1"=="Debug" (
    set "CONFIG=Debug"
    shift
) else if /I "%~1"=="Release" (
    set "CONFIG=Release"
    shift
)
:collect_args
if "%~1"=="" goto args_done
set "EXTRA_ARGS=!EXTRA_ARGS! %1"
shift
goto collect_args
:args_done

set "BUILD_DIR=%ROOT_DIR%\build"
set "EXE_PATH=%BUILD_DIR%\%CONFIG%\numkit_ide.exe"
if not exist "%EXE_PATH%" if exist "%BUILD_DIR%\numkit_ide.exe" set "EXE_PATH=%BUILD_DIR%\numkit_ide.exe"

if not exist "%EXE_PATH%" (
    echo [numkit-ide] numkit_ide.exe not found. Building %CONFIG% first...
    call "%~dp0native-build.cmd" "%CONFIG%"
    if errorlevel 1 exit /b 1
    set "EXE_PATH=%BUILD_DIR%\%CONFIG%\numkit_ide.exe"
    if not exist "!EXE_PATH!" if exist "%BUILD_DIR%\numkit_ide.exe" set "EXE_PATH=%BUILD_DIR%\numkit_ide.exe"
)

if not exist "%EXE_PATH%" (
    echo [ERROR] Build failed, numkit_ide.exe not found.
    exit /b 1
)

echo [numkit-ide] Launching Native IDE: "%EXE_PATH%"!EXTRA_ARGS!
"%EXE_PATH%"!EXTRA_ARGS!
set "EXIT_CODE=%ERRORLEVEL%"
endlocal & exit /b %EXIT_CODE%
