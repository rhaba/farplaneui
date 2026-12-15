<#
.SYNOPSIS
    Fetches the Phoenix checkout (phoenixffxi/Phoenix) that the monster data was generated from, for the data tools.

.DESCRIPTION
    The commit is the one in assets\mobdb\resist\meva.dat's header (written by tools\gen_mobresist.py). It is
    shallow-fetched into out\phoenix (or -Dir) and checked out there; run again, it changes nothing when that commit
    is already checked out. Prints the folder, for:
        python tools\gen_mobresist.py <folder> <temp folder>      then diff against assets\mobdb\resist
        python tools\phoenix_mobs.py <folder> --dry-run
    -Commit fetches another commit instead (to regenerate from a newer Phoenix).

.EXAMPLE
    tools\fetch_phoenix.ps1
.EXAMPLE
    tools\fetch_phoenix.ps1 -Commit 0123abc...
#>
#Requires -Version 7
[CmdletBinding()]
param(
    [string]$Commit,
    [string]$Dir = (Join-Path $PSScriptRoot '..\out\phoenix')
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

if (-not $Commit) {
    $meva = Join-Path $root 'assets\mobdb\resist\meva.dat'
    $header = Get-Content $meva -TotalCount 1
    if ($header -notmatch 'commit ([0-9a-f]{40})') { throw "No Phoenix commit in the header of $meva" }
    $Commit = $Matches[1]
}

New-Item -ItemType Directory -Force $Dir | Out-Null
$Dir = (Resolve-Path $Dir).Path
if (-not (Test-Path (Join-Path $Dir '.git'))) {
    git -C $Dir init -q
    git -C $Dir remote add origin https://github.com/phoenixffxi/Phoenix.git
}
$head = git -C $Dir rev-parse -q --verify HEAD 2>$null
if ($head -ne $Commit) {
    git -C $Dir fetch -q --depth 1 origin $Commit
    if ($LASTEXITCODE -ne 0) { throw "Fetching Phoenix commit $Commit failed" }
    git -C $Dir -c advice.detachedHead=false checkout -q FETCH_HEAD
    if ($LASTEXITCODE -ne 0) { throw "Checking out Phoenix commit $Commit failed" }
}
Write-Host "Phoenix $Commit in $Dir"
