@echo off
setlocal
cd /d "%~dp0.."

echo [numkit-ide] Starting WebAssembly (Emscripten) build...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0web-build.ps1" -InstallEmsdk %*
if errorlevel 1 (
    echo [numkit-ide] Web build failed!
    exit /b 1
)

endlocal
