<#
.SYNOPSIS
    Builds FarplaneUI (x86 Release, /W4 /WX) and runs every test: the plugin, the tests target, ctest, GearSwap.

.DESCRIPTION
    The check the pre-commit hook (tools\hooks\pre-commit) runs, and the one to run by hand before calling work done.
    Sets up the Visual Studio x86 tools itself, so it runs from any shell. Exit 0: everything built and passed.
#>
#Requires -Version 7
$ErrorActionPreference = 'Stop'
Set-Location (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath  = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars  = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path $vcvars)) { throw 'Visual Studio C++ tools not found (vcvarsall.bat)' }

foreach ($step in @(
        'cmake --preset x86-Release',
        'cmake --build --preset x86-Release',
        'cmake --build --preset x86-Release --target tests',
        'ctest --test-dir out\build\x86-Release --output-on-failure',
        'out\build\x86-Release\test_gearswap.exe')) {
    Write-Host "== $step" -ForegroundColor Cyan
    cmd /c "`"$vcvars`" x86 >nul 2>nul && $step"
    if ($LASTEXITCODE -ne 0) { Write-Host "Failed: $step" -ForegroundColor Red; exit 1 }
}
Write-Host 'check: build and every test passed' -ForegroundColor Green
