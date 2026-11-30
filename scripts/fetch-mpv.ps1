#requires -Version 5.1
<#
.SYNOPSIS
    Downloads a prebuilt libmpv (shinchiro Windows build) and lays it out under
    third_party/mpv so ZuraPlayer's mpv backend can be built.

.DESCRIPTION
    Re-running the script is safe; it replaces the previously downloaded files.
    Requires internet access. Uses curl when available (with --ssl-no-revoke to
    survive TLS revocation-check failures) and falls back to Invoke-WebRequest.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts/fetch-mpv.ps1
#>
param(
    [string]$Destination = (Join-Path $PSScriptRoot '..\third_party\mpv')
)

$ErrorActionPreference = 'Stop'

function Write-Step([string]$text) {
    Write-Host "==> $text" -ForegroundColor Cyan
}

function Get-RemoteFile([string]$url, [string]$outFile) {
    $ErrorActionPreference = 'Continue'
    $curl = (Get-Command curl.exe -ErrorAction SilentlyContinue).Source
    if ($curl) {
        & $curl -L -sS --ssl-no-revoke --fail --retry 3 --retry-delay 2 --connect-timeout 30 `
            -o $outFile $url
        if ($LASTEXITCODE -eq 0) { return }
        Write-Host "curl failed ($LASTEXITCODE), falling back to Invoke-WebRequest" -ForegroundColor Yellow
    }
    Invoke-WebRequest -Uri $url -OutFile $outFile -UseBasicParsing
}

function Expand-SevenZip([string]$archive, [string]$outDir) {
    $ErrorActionPreference = 'Continue'

    $tar = (Get-Command tar.exe -ErrorAction SilentlyContinue).Source
    if ($tar) {
        & $tar -xf $archive -C $outDir 2>&1 | Out-Null
        if ($LASTEXITCODE -eq 0) { return }
    }

    $sevenZip = Join-Path (Split-Path $archive -Parent) '7zr.exe'
    if (-not (Test-Path $sevenZip)) {
        Write-Step 'Downloading the standalone 7zr extractor'
        Get-RemoteFile 'https://www.7-zip.org/a/7zr.exe' $sevenZip
    }
    & $sevenZip x $archive "-o$outDir" -y *> $null
    if ($LASTEXITCODE -ne 0) {
        throw 'Could not extract the archive. Extract it manually and copy include/mpv and libmpv-2.dll into third_party/mpv.'
    }
}

$Destination = [System.IO.Path]::GetFullPath($Destination)
$includeDir = Join-Path $Destination 'include'
$binDir = Join-Path $Destination 'bin'
$downloadDir = Join-Path $Destination '_download'

Write-Step 'Querying the latest mpv-dev build'
$api = 'https://api.github.com/repos/shinchiro/mpv-winbuild-cmake/releases/latest'
$release = Invoke-RestMethod -Uri $api -Headers @{ 'User-Agent' = 'ZuraPlayer-setup' }

$asset = $release.assets |
    Where-Object { $_.name -match '^mpv-dev-x86_64-.*\.7z$' } |
    Select-Object -First 1

if (-not $asset) {
    throw 'Could not find an mpv-dev-x86_64 asset in the latest release. Install libmpv manually into third_party/mpv.'
}

Write-Step "Downloading $($asset.name)"
New-Item -ItemType Directory -Force -Path $downloadDir | Out-Null
$archive = Join-Path $downloadDir $asset.name
if ((Test-Path $archive) -and ((Get-Item $archive).Length -eq $asset.size)) {
    Write-Host '  using cached archive'
} else {
    Get-RemoteFile $asset.browser_download_url $archive
}

Write-Step 'Extracting'
$extractDir = Join-Path $downloadDir 'extracted'
if (Test-Path $extractDir) { Remove-Item $extractDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $extractDir | Out-Null
Expand-SevenZip $archive $extractDir

$header = Get-ChildItem -Path $extractDir -Recurse -Filter client.h |
    Where-Object { $_.DirectoryName -like '*mpv*' } |
    Select-Object -First 1
if (-not $header) { throw 'client.h was not found in the archive.' }

$dll = Get-ChildItem -Path $extractDir -Recurse -Include 'libmpv-2.dll', 'mpv-2.dll' |
    Select-Object -First 1
if (-not $dll) { throw 'libmpv-2.dll was not found in the archive.' }

Write-Step 'Installing headers and runtime'
New-Item -ItemType Directory -Force -Path (Join-Path $includeDir 'mpv') | Out-Null
New-Item -ItemType Directory -Force -Path $binDir | Out-Null

$header.Directory.GetFiles('*.h') | ForEach-Object {
    Copy-Item $_.FullName (Join-Path $includeDir 'mpv') -Force
}

# The dev package does not always ship the D3D11 render backend header even
# though libmpv supports it. Fetch it from the exact build commit when needed.
$d3d11Header = Join-Path $includeDir 'mpv\render_d3d11.h'
if (-not (Test-Path $d3d11Header)) {
    Write-Step 'Fetching the D3D11 render backend header'
    $commit = if ($asset.name -match '-git-([0-9a-f]+)') { $Matches[1] } else { 'master' }
    $url = "https://raw.githubusercontent.com/mpv-player/mpv/$commit/include/mpv/render_d3d11.h"
    try {
        Get-RemoteFile $url $d3d11Header
    } catch {
        Write-Host '  WARNING: could not fetch render_d3d11.h; the mpv build will fail.' -ForegroundColor Yellow
    }
}

Copy-Item $dll.FullName (Join-Path $binDir 'libmpv-2.dll') -Force

# libmpv statically imports vulkan-1.dll. Builds from 2024+ need a Vulkan 1.1+
# loader; some machines still have a 1.0.x loader in System32, which makes
# LoadLibrary fail with "vkGetPhysicalDeviceProperties2 not found".
Write-Step 'Ensuring a Vulkan 1.1+ loader'
Add-Type -ErrorAction SilentlyContinue @"
using System;
using System.Runtime.InteropServices;
public static class ZuraNative {
    [DllImport("kernel32", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern IntPtr LoadLibraryW(string path);
    [DllImport("kernel32", SetLastError = true, CharSet = CharSet.Ansi)]
    public static extern IntPtr GetProcAddress(IntPtr module, string name);
    [DllImport("kernel32")]
    public static extern bool FreeLibrary(IntPtr module);
}
"@

function Test-Vulkan11([string]$path) {
    if (-not (Test-Path $path)) { return $false }
    $module = [ZuraNative]::LoadLibraryW($path)
    if ($module -eq [IntPtr]::Zero) { return $false }
    $ok = [ZuraNative]::GetProcAddress($module, 'vkGetPhysicalDeviceProperties2') -ne [IntPtr]::Zero
    [ZuraNative]::FreeLibrary($module) | Out-Null
    return $ok
}

$vulkanTarget = Join-Path $binDir 'vulkan-1.dll'
if (Test-Vulkan11 $vulkanTarget) {
    Write-Host "  keeping $vulkanTarget"
} elseif (Test-Vulkan11 'C:\Windows\System32\vulkan-1.dll') {
    # libmpv imports vulkan-1.dll at load time. Bundle the system loader so the
    # Release folder also works on machines that only have an older loader (or
    # none at all). The loader itself is the Khronos runtime, redistributable.
    Write-Step 'Bundling the system Vulkan loader'
    Copy-Item 'C:\Windows\System32\vulkan-1.dll' $vulkanTarget -Force
    Write-Host "  bundled loader from C:\Windows\System32\vulkan-1.dll"
} else {
    $candidates = @()
    foreach ($root in @('C:\Program Files\Google\Chrome\Application',
                        'C:\Program Files (x86)\Microsoft\Edge\Application')) {
        if (Test-Path $root) {
            $candidates += Get-ChildItem $root -Directory -ErrorAction SilentlyContinue |
                Sort-Object Name -Descending |
                ForEach-Object { Join-Path $_.FullName 'vulkan-1.dll' }
        }
    }

    $found = $candidates | Where-Object { Test-Vulkan11 $_ } | Select-Object -First 1
    if ($found) {
        Copy-Item $found $vulkanTarget -Force
        Write-Host "  bundled loader from $found"
    } else {
        Write-Host '  WARNING: no Vulkan 1.1+ loader found. Install the Vulkan runtime from' -ForegroundColor Yellow
        Write-Host '           https://vulkan.lunarg.com/, or the player will fail to load libmpv.' -ForegroundColor Yellow
    }
}

Write-Step 'Done'
Write-Host "  headers : $includeDir\mpv\client.h"
Write-Host "  runtime : $binDir\libmpv-2.dll"
Write-Host ''
Write-Host 'Re-run CMake configure to enable the mpv backend, then build.' -ForegroundColor Green
