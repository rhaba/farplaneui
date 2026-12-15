<#
.SYNOPSIS
    Builds FarplaneUI with MSVC code analysis (/analyze) and lists what it finds.

.DESCRIPTION
    A separate build folder (out\build\analyze, nothing deployed), rebuilt from clean every run (warnings come only from
    files that compile, so an incremental run would report 0), the plugin and the GearSwap runtime only. Prints one
    line per distinct finding (file(line): warning Cnnnn: text), the count per warning, and writes them to
    out\build\analyze\analyze.txt. Findings in the Ashita SDK, ImGui and the Windows headers are left out: they aren't
    ours to fix. Too slow for the pre-commit hook. Exit 0 unless the build itself fails; -Gate makes any finding fail.
#>
#Requires -Version 7
param([switch]$Gate)
$ErrorActionPreference = 'Stop'
Set-Location (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath  = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars  = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path $vcvars)) { throw 'Visual Studio C++ tools not found (vcvarsall.bat)' }

$dir = 'out\build\analyze'
$log = Join-Path $dir 'build.log'
New-Item -ItemType Directory -Force $dir | Out-Null
Remove-Item $log -ErrorAction SilentlyContinue
foreach ($step in @(
        "cmake --preset x86-Release -B $dir -DFARPLANEUI_ANALYZE=ON -DFARPLANEUI_DEPLOY_DIR=",
        "cmake --build $dir --target FarplaneUI --clean-first")) {
    Write-Host "== $step" -ForegroundColor Cyan
    cmd /c "`"$vcvars`" x86 >nul 2>nul && $step" *>&1 | Tee-Object -FilePath $log -Append | Out-Null
    if ($LASTEXITCODE -ne 0) { Get-Content $log -Tail 40; Write-Host "Failed: $step" -ForegroundColor Red; exit 1 }
}

$root  = (Get-Location).Path.TrimEnd('\') + '\'
$found = Get-Content $log |
    Where-Object { $_ -match 'warning C(6|26|28|33)\d{2,3}' } |
    ForEach-Object { $_.Trim() -replace [regex]::Escape($root), '' } |
    Where-Object { $_ -notmatch '^(Ashita\\|.*\\Windows Kits\\|.*\\Microsoft Visual Studio\\)' -and $_ -notmatch '(\\|^)imgui' } |
    Sort-Object -Unique
$found | Set-Content (Join-Path $dir 'analyze.txt')
$found | ForEach-Object { Write-Host $_ }
Write-Host ''
$found | ForEach-Object { if ($_ -match 'warning (C\d+)') { $Matches[1] } } | Group-Object | Sort-Object Count -Descending |
    ForEach-Object { Write-Host ('{0,5}  {1}' -f $_.Count, $_.Name) }
Write-Host ("analyze: {0} findings in FarplaneUI's code (list: {1})" -f $found.Count, (Join-Path $dir 'analyze.txt')) -ForegroundColor Green
if ($Gate -and $found.Count -gt 0) { exit 1 }
