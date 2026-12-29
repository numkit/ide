<#
.SYNOPSIS
    Builds NumKit IDE for WebAssembly (Emscripten). Delegates to numkit/bundle when present so the
    full Dedicated Web Worker engine (numkit_worker) is built alongside numkit_ide.
#>
param(
    [ValidateSet("Release", "Debug")]
    [string]$BuildType = "Release",
    [switch]$InstallEmsdk,
    [switch]$Clean,
    [switch]$Serve,
    [switch]$OpenBrowser,
    [switch]$SkipBuildIfPresent,
    [int]$Port = 8080
)

$ErrorActionPreference = "Stop"
$IdeRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path

$BundleScriptCandidates = @(
    (Join-Path $IdeRoot "..\..\scripts\windows\web-build.ps1"),
    (Join-Path $IdeRoot "..\bundle\scripts\windows\web-build.ps1")
)
foreach ($cand in $BundleScriptCandidates) {
    if (Test-Path $cand) {
        $bundleScript = (Resolve-Path $cand).Path
        Write-Host "[WASM] Delegating full Web IDE + worker build to $bundleScript ..." -ForegroundColor Cyan
        & $bundleScript @PSBoundParameters
        exit $LASTEXITCODE
    }
}

$BuildDir = Join-Path $IdeRoot "build_wasm"
$OutDir   = Join-Path $IdeRoot "dist\web"

function Find-Or-Activate-Emsdk {
    if (Get-Command "emcmake" -ErrorAction SilentlyContinue) {
        return
    }

    $candidates = @(
        @(
            $env:EMSDK,
            (Join-Path $IdeRoot ".emsdk"),
            (Join-Path $IdeRoot "..\guikit\bundle\.emsdk"),
            (Join-Path $IdeRoot "..\..\guikit\bundle\.emsdk"),
            (Join-Path $HOME "emsdk"),
            "C:\emsdk"
        ) | Where-Object { $_ -and (Test-Path (Join-Path $_ "emsdk_env.ps1")) }
    )

    if ($candidates.Count -gt 0) {
        $emsdkDir = (Resolve-Path $candidates[0]).Path
        Write-Host "[WASM] Activating Emscripten SDK from $emsdkDir ..." -ForegroundColor Cyan
        & (Join-Path $emsdkDir "emsdk_env.ps1")
        if (Get-Command "emcmake" -ErrorAction SilentlyContinue) {
            return
        }
    }

    if ($InstallEmsdk) {
        $localEmsdk = if ($candidates.Count -gt 0) { $candidates[0] } else { Join-Path $IdeRoot ".emsdk" }
        if (-not (Test-Path $localEmsdk)) {
            Write-Host "[WASM] Cloning emsdk into $localEmsdk ..." -ForegroundColor Cyan
            git clone --depth 1 https://github.com/emscripten-core/emsdk.git $localEmsdk
        }
        Push-Location $localEmsdk
        try {
            & .\emsdk.ps1 install latest
            if ($LASTEXITCODE -ne 0) { throw "emsdk install latest failed." }
            & .\emsdk.ps1 activate latest
            if ($LASTEXITCODE -ne 0) { throw "emsdk activate latest failed." }
            & .\emsdk_env.ps1
        } finally {
            Pop-Location
        }
        if (-not (Get-Command "emcmake" -ErrorAction SilentlyContinue)) {
            throw "Failed to activate 'emcmake' even after installing emsdk."
        }
        return
    }

    throw "Emscripten ('emcmake') not found in PATH. Run with -InstallEmsdk to install it automatically."
}

function Ensure-Ninja {
    if (Get-Command "ninja" -ErrorAction SilentlyContinue) {
        return
    }
    $vsNinja = Get-ChildItem -Path "C:\Program Files\Microsoft Visual Studio", "C:\Program Files (x86)\Microsoft Visual Studio" `
        -Filter "ninja.exe" -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($vsNinja) {
        $ninjaDir = Split-Path -Parent $vsNinja.FullName
        Write-Host "[WASM] Adding Visual Studio Ninja to PATH: $ninjaDir" -ForegroundColor Cyan
        $env:PATH = "$ninjaDir;$env:PATH"
    }
}

if ($Clean) {
    if (Test-Path $BuildDir) { Remove-Item -Recurse -Force $BuildDir }
    if (Test-Path $OutDir)   { Remove-Item -Recurse -Force $OutDir }
}

Ensure-Ninja
Find-Or-Activate-Emsdk

$IndexHtml = Join-Path $OutDir "index.html"
$IdeWasm   = Join-Path $OutDir "numkit_ide.wasm"
$NeedBuild = (-not $SkipBuildIfPresent) -or (-not (Test-Path $IndexHtml)) -or (-not (Test-Path $IdeWasm))

if ($NeedBuild) {
    $CacheFile = Join-Path $BuildDir "CMakeCache.txt"
    if (-not (Test-Path $CacheFile)) {
        Write-Host "[WASM] Configuring standalone numkit_ide ($BuildType) ..." -ForegroundColor Cyan
        & emcmake cmake -G Ninja -S $IdeRoot -B $BuildDir `
            "-DCMAKE_BUILD_TYPE=$BuildType" `
            "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF" `
            "-DNUMKIT_IDE_BUILD_TESTS=OFF"
        if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed." }
    }

    Write-Host "[WASM] Building numkit_ide ..." -ForegroundColor Cyan
    & cmake --build $BuildDir --target numkit_ide --parallel
    if ($LASTEXITCODE -ne 0) { throw "WebAssembly build failed." }

    New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
    foreach ($artifact in @("numkit_ide.js", "numkit_ide.wasm", "numkit_ide.data")) {
        $src = Join-Path $BuildDir $artifact
        if (Test-Path $src) {
            Copy-Item $src (Join-Path $OutDir $artifact) -Force
        }
    }

    $GitRev = "nogit"
    try {
        $gitOut = (& git -C $IdeRoot rev-parse --short=8 HEAD 2>$null)
        if ($LASTEXITCODE -eq 0 -and $gitOut) { $GitRev = $gitOut.Trim() }
    } catch {}
    $IdeHash = (Get-FileHash -Algorithm SHA256 (Join-Path $OutDir "numkit_ide.wasm")).Hash.Substring(0, 12).ToLowerInvariant()
    $BuildId = "$GitRev-$IdeHash"

    $IdeWebDir = Join-Path $IdeRoot "web"
    $RawIndex = [System.IO.File]::ReadAllText((Join-Path $BuildDir "numkit_ide.html"), [System.Text.Encoding]::UTF8)
    [System.IO.File]::WriteAllText((Join-Path $OutDir "index.html"), $RawIndex.Replace("__NUMKIT_BUILD_ID__", $BuildId), (New-Object System.Text.UTF8Encoding($false)))

    $SwSrc = Join-Path $IdeWebDir "sw.js"
    if (Test-Path $SwSrc) {
        $RawSw = [System.IO.File]::ReadAllText($SwSrc, [System.Text.Encoding]::UTF8)
        [System.IO.File]::WriteAllText((Join-Path $OutDir "sw.js"), $RawSw.Replace("__NUMKIT_BUILD_ID__", $BuildId), (New-Object System.Text.UTF8Encoding($false)))
    }
    $ManifestSrc = Join-Path $IdeWebDir "manifest.webmanifest"
    if (Test-Path $ManifestSrc) {
        Copy-Item $ManifestSrc (Join-Path $OutDir "manifest.webmanifest") -Force
    }
    $IconsSrc = Join-Path $IdeWebDir "icons"
    if (Test-Path $IconsSrc) {
        $IconsDst = Join-Path $OutDir "icons"
        New-Item -ItemType Directory -Force -Path $IconsDst | Out-Null
        Copy-Item (Join-Path $IconsSrc "*.png") $IconsDst -Force
    }
    Set-Content -Path (Join-Path $OutDir ".nojekyll") -Value "" -NoNewline

    Write-Host ""
    Write-Host "[WASM] Standalone WebAssembly PWA bundle ready in: $OutDir (BUILD_ID=$BuildId)" -ForegroundColor Green
    Get-ChildItem $OutDir | Select-Object Name, @{Name="SizeKB";Expression={[math]::Round($_.Length / 1KB, 1)}} | Format-Table -AutoSize
} else {
    Write-Host "[WASM] Using existing WebAssembly bundle in: $OutDir" -ForegroundColor Green
}

if ($Serve) {
    $Url = "http://localhost:$Port/index.html"
    Write-Host "[WASM] Serving $Url (Ctrl+C to stop) ..." -ForegroundColor Yellow
    if ($OpenBrowser) {
        Start-Process $Url
    }
    $PythonCmd = if ($env:EMSDK_PYTHON -and (Test-Path $env:EMSDK_PYTHON)) {
        $env:EMSDK_PYTHON
    } else {
        "python"
    }
    & $PythonCmd -m http.server $Port --directory $OutDir
}
