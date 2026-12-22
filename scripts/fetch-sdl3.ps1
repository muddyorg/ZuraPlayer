#requires -Version 5.1
<#
.SYNOPSIS
    Downloads the prebuilt SDL3 development package and lays it out under
    third_party/sdl3, so the SDL window backend can be built on Windows.

.DESCRIPTION
    Only needed for the Windows side: with -DZURA_WINDOW_BACKEND=sdl you can
    build the SDL implementation of IWindow here and check it without a Linux
    box. On Linux the distribution's libsdl3-dev is used instead.

    Re-running is safe; it replaces the previous download. Uses curl when
    available and falls back to Invoke-WebRequest. GitHub is slow or blocked on
    some networks, so a mirror prefix can be supplied with -Mirror.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts/fetch-sdl3.ps1

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File scripts/fetch-sdl3.ps1 `
        -Mirror 'https://gh-proxy.com/'
#>
param(
    [string]$Version = '3.4.22',
    [string]$Destination = (Join-Path $PSScriptRoot '..\third_party\sdl3'),
    [string]$Mirror = ''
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

$archive = "SDL3-devel-$Version-VC.zip"
$url = "https://github.com/libsdl-org/SDL/releases/download/release-$Version/$archive"
if ($Mirror) { $url = $Mirror.TrimEnd('/') + '/' + $url }

$destination = [IO.Path]::GetFullPath($Destination)
$downloadDir = Join-Path $destination '_download'
New-Item -ItemType Directory -Force -Path $downloadDir | Out-Null
$zipPath = Join-Path $downloadDir $archive

Write-Step "下载 $archive"
Get-RemoteFile $url $zipPath
if (-not (Test-Path $zipPath)) { throw "下载失败: $url" }

Write-Step "解压到 $destination"
$staging = Join-Path $downloadDir 'staging'
Remove-Item $staging -Recurse -Force -ErrorAction SilentlyContinue
Expand-Archive -Path $zipPath -DestinationPath $staging -Force

$root = Join-Path $staging "SDL3-$Version"
if (-not (Test-Path $root)) { throw "解压结果缺少 SDL3-$Version 目录" }

# Keep the CMake package layout (cmake/ include/ lib/x64/) that
# SDL3Config.cmake expects, and drop the bulky debug symbols.
Remove-Item (Join-Path $destination 'cmake') -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $destination 'include') -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item (Join-Path $destination 'lib') -Recurse -Force -ErrorAction SilentlyContinue
Copy-Item (Join-Path $root 'cmake') $destination -Recurse
Copy-Item (Join-Path $root 'include') $destination -Recurse
Copy-Item (Join-Path $root 'lib') $destination -Recurse
Get-ChildItem $destination -Recurse -Filter *.pdb | Remove-Item -Force -ErrorAction SilentlyContinue
Copy-Item (Join-Path $root 'LICENSE.txt') $destination -Force

Remove-Item $staging -Recurse -Force -ErrorAction SilentlyContinue

Write-Step "完成: $destination"
Write-Host "   配置: cmake -DZURA_WINDOW_BACKEND=sdl -DSDL3_DIR=$destination\cmake ..."