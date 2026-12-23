@echo off
setlocal
cd /d "%~dp0.."

echo [numkit-ide] Building WebAssembly bundle and launching in browser...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0web-build.ps1" -InstallEmsdk -Serve -OpenBrowser %*
if errorlevel 1 (
    echo [numkit-ide] Web run failed!
    exit /b 1
)

endlocal
