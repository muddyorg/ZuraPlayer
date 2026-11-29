#requires -Version 5.1
<#
.SYNOPSIS
    Configures the CMake project with the Visual Studio 2026 generator and opens
    the resulting solution.

.PARAMETER Build
    Also build the Debug configuration before launching Visual Studio.

.EXAMPLE
    pwsh -File scripts/vs.ps1
    pwsh -File scripts/vs.ps1 -Build
#>
param(
    [switch]$Build
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root 'build'

function Find-VsTool([string]$relative, [string]$fallback) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $vsPath = & $vswhere -latest -property installationPath
        if ($vsPath) {
            $candidate = Join-Path $vsPath $relative
            if (Test-Path $candidate) { return $candidate }
        }
    }
    return $fallback
}

$cmake = Find-VsTool 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' 'cmake'
$devenv = Find-VsTool 'Common7\IDE\devenv.exe' ''

Write-Host "Using CMake: $cmake" -ForegroundColor Cyan
& $cmake -S $root -B $buildDir -G "Visual Studio 18 2026" -A x64
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }

if ($Build) {
    & $cmake --build $buildDir --config Debug
    if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }
}

$solution = Join-Path $root 'ZuraPlayer.slnx'
if (-not (Test-Path $solution)) { $solution = Join-Path $buildDir 'ZuraPlayer.slnx' }

if ($devenv -and (Test-Path $devenv)) {
    Start-Process $devenv $solution
} else {
    Start-Process $solution
}
