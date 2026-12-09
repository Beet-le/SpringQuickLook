# Packages SpringQuickLook.Qt as a self-contained portable folder (LGPL dynamic Qt).
# Usage: pwsh -File scripts\pack-portable.ps1 [-Configuration Release] [-SkipArchive]
param(
    [string]$Configuration = "Release",
    [switch]$SkipArchive
)

$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root "build"
$exe = Join-Path $build "SpringQuickLook.Qt.exe"
$qtBin = "D:\Qt\6.12.0\msvc2022_64\bin"
$windeployqt = Join-Path $qtBin "windeployqt.exe"

if (-not (Test-Path $exe)) {
    Write-Host "Executable missing, building first..."
    & (Join-Path $PSScriptRoot "build.cmd")
    if ($LASTEXITCODE -ne 0) { throw "build failed" }
}

$dist = Join-Path $root "dist\SpringQuickLook.Qt-portable"
if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force $dist | Out-Null

# Core binaries
Copy-Item $exe $dist -Force
Copy-Item (Join-Path $root "third_party\pdfium\pdfium.dll") $dist -Force
Copy-Item (Join-Path $root "third_party\SpringQuickLook.Native64.dll") $dist -Force
Copy-Item (Join-Path $root "third_party\webview2\WebView2Loader.dll") $dist -Force
# LAV Filters for DirectShow video/audio decoding (private deployment)
Copy-Item (Join-Path $root "third_party\LAVFilters-x64") $dist -Recurse -Force
# Office bridge (.NET + Syncfusion), optional: built by scripts\build-office-bridge.cmd
$bridge = Join-Path $root "office-bridge\bin"
if (Test-Path $bridge) {
    Copy-Item $bridge (Join-Path $dist "OfficeBridge") -Recurse -Force
}

# Release hygiene: no debug symbols / metadata may leak into the package
Get-ChildItem $dist -Recurse -Include "*.pdb","*.winmd" | Remove-Item -Force

# Qt runtime (dynamic, LGPL-compliant) + VC runtime for self-containment
& $windeployqt --release --no-translations --no-opengl-sw --no-system-d3d-compiler `
    --compiler-runtime (Join-Path $dist "SpringQuickLook.Qt.exe")
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed" }

# Portable mode marker (settings live in UserData\ next to the exe)
New-Item -ItemType File -Force (Join-Path $dist "portable.lock") | Out-Null

$size = (Get-ChildItem $dist -Recurse -File | Measure-Object Length -Sum).Sum
Write-Host ("Portable package: {0}" -f $dist)
Write-Host ("Total size: {0:N1} MB" -f ($size / 1MB))

if (-not $SkipArchive) {
    $archives = Join-Path $root "dist"
    $zipPath = Join-Path $archives "SpringQuickLook.Qt-portable.zip"
    Remove-Item $zipPath -ErrorAction SilentlyContinue
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::CreateFromDirectory(
        $dist, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $true)
    Write-Host ("Zip archive: {0} ({1:N1} MB)" -f $zipPath, ((Get-Item $zipPath).Length / 1MB))

    # Prefer 7-Zip when available (smaller archive), otherwise zip stands alone.
    $sevenZip = $null
    foreach ($candidate in @("C:\Program Files\7-Zip\7z.exe", "C:\Program Files (x86)\7-Zip\7z.exe")) {
        if (Test-Path $candidate) { $sevenZip = $candidate; break }
    }
    if (-not $sevenZip) {
        $cmd = Get-Command 7z.exe -ErrorAction SilentlyContinue
        if ($cmd) { $sevenZip = $cmd.Source }
    }
    if ($sevenZip) {
        $sevenPath = Join-Path $archives "SpringQuickLook.Qt-portable.7z"
        Remove-Item $sevenPath -ErrorAction SilentlyContinue
        & $sevenZip a -t7z -mx=9 $sevenPath (Join-Path $dist "*") | Out-Null
        if ($LASTEXITCODE -eq 0) {
            Write-Host ("7z archive: {0} ({1:N1} MB)" -f $sevenPath, ((Get-Item $sevenPath).Length / 1MB))
        } else {
            Write-Warning "7z compression failed; zip archive remains available."
        }
    } else {
        # No 7-Zip install: Windows' bundled bsdtar (libarchive) writes 7zip too.
        $sevenPath = Join-Path $archives "SpringQuickLook.Qt-portable.7z"
        Remove-Item $sevenPath -ErrorAction SilentlyContinue
        & "$env:SystemRoot\System32\tar.exe" --format=7zip -cf $sevenPath -C $archives "SpringQuickLook.Qt-portable"
        if ($LASTEXITCODE -eq 0 -and (Test-Path $sevenPath)) {
            Write-Host ("7z archive (bsdtar): {0} ({1:N1} MB)" -f $sevenPath, ((Get-Item $sevenPath).Length / 1MB))
        } else {
            Write-Warning "bsdtar 7z compression failed; zip archive remains available."
        }
    }
}
