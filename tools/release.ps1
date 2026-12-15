<#
.SYNOPSIS
    Builds a FarplaneUI release: x86 Release build, every test, the staged files, the installer and its checksums.
    With -Publish it also puts the installer in the members section of farplane.org.

.DESCRIPTION
    The version is kPluginVersion in src\version.hpp: bump that first. Output goes to release\<version>\:
        FarplaneUI-Setup-<version>.exe    the installer (installer\FarplaneUI.iss, Inno Setup 6)
        SHA256SUMS.txt                    the installer's and the plugin DLL's SHA-256
        FarplaneUI-Install-Guide.md       the guide for this version (also inside the installer)

    What goes in the installer:
        plugins\FarplaneUI.dll            bin\FarplaneUI.dll from this build
        resources\farplaneui\             the files git tracks under assets\
        polplugins\DATs\EmberGlass\       installer\payload\polplugins\DATs\EmberGlass\
        docs\FarplaneUI\                  README.md (the guide) and README.txt, filled in for this version
        vc_redist.x86.exe                 Microsoft's x86 runtime, run only when the player's is missing or older

    -Publish (needs wrangler signed in to the Farplane Cloudflare account, and the site folder):
        1. uploads the installer to R2: farplane-media/releases/farplaneui/FarplaneUI-Setup-<version>.exe
        2. points lib\farplaneui.js at it (version, date, file, size, SHA-256)
        3. regenerates site\portal\farplaneui-guide.html from the guide
        4. deploys the site (npm run deploy)
        5. checks that https://farplane.org/api/farplaneui/latest reports the new version
    The previous download stays in R2; the script prints the command that deletes it once the new one is confirmed.

    Signing (Microsoft Artifact Signing, formerly Trusted Signing; see docs\signing.md for the one-time setup):
        plugins\FarplaneUI.dll, the installer and its uninstaller are Authenticode-signed and timestamped, so
        Windows (SmartScreen, Defender) sees them as published by the verified identity on the certificate profile.
        Needs tools\signing.json filled in, the .NET 10 runtime (x64), and a signed-in Azure identity that holds
        the "Artifact Signing Certificate Profile Signer" role (az login, or AZURE_CLIENT_ID/SECRET/TENANT_ID).
        SHA256SUMS.txt and the guide's DLL hash are of the signed files. -Unsigned skips signing for a local test
        build; -Publish refuses it.

.EXAMPLE
    tools\release.ps1
.EXAMPLE
    tools\release.ps1 -Publish
.EXAMPLE
    tools\release.ps1 -Unsigned
#>
#Requires -Version 7
[CmdletBinding()]
param(
    [switch]$Publish,
    [switch]$Unsigned,
    [string]$Released = (Get-Date -Format 'yyyy-MM-dd'),
    [string]$SiteDir = (Join-Path $PSScriptRoot '..\..\ffx-farplanesite'),
    [string]$SiteUrl = 'https://farplane.org',
    [string]$SigningConfig = (Join-Path $PSScriptRoot 'signing.json'),
    [string]$SigningClientVersion = '1.0.151'
)

$ErrorActionPreference = 'Stop'
if ($Unsigned -and $Publish) { throw 'A published release is always signed: drop -Unsigned.' }
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root
$inv = [Globalization.CultureInfo]::InvariantCulture

function Step([string]$text) { Write-Host "`n== $text" -ForegroundColor Cyan }

# ---- version ------------------------------------------------------------------------------------------------
$m = Select-String -Path src\version.hpp -Pattern 'constexpr double kPluginVersion = ([0-9]+(\.[0-9]+)?);'
if (-not $m) { throw 'kPluginVersion not found in src\version.hpp' }
$version = $m.Matches[0].Groups[1].Value
$shown = [double]::Parse($version, $inv).ToString('0.00', $inv) # what Ashita and /fpui status print
$setupName = "FarplaneUI-Setup-$version.exe"
$outDir = Join-Path $root "release\$version"
Write-Host "FarplaneUI $version (shown as $shown), released $Released"

# ---- tools --------------------------------------------------------------------------------------------------
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path $vcvars)) { throw 'Visual Studio C++ tools not found (vcvarsall.bat)' }
$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 not found. Install it: winget install JRSoftware.InnoSetup' }

function Invoke-Vc([string]$command) {
    cmd /c "`"$vcvars`" x86 >nul 2>nul && $command"
    if ($LASTEXITCODE -ne 0) { throw "Failed ($LASTEXITCODE): $command" }
}

# ---- publish preflight --------------------------------------------------------------------------------------
# A publish needs Wrangler signed in to the account that holds farplane-media. Checked before the build, so a
# missing or wrong login stops here in seconds instead of at the upload.
if ($Publish) {
    Step 'Publish preflight'
    if (-not (Test-Path (Join-Path $SiteDir 'lib\farplaneui.js'))) { throw "Site not found: $SiteDir (pass -SiteDir)" }
    $env:WRANGLER_HIDE_BANNER = 'true'
    Push-Location $SiteDir
    try {
        $who = (npx wrangler whoami 2>&1) -join "`n"
        $buckets = (npx wrangler r2 bucket list 2>&1) -join "`n"
    } finally { Pop-Location }
    if ($who -match 'not authenticated') {
        throw "Wrangler is not signed in. In a terminal (it opens a browser): cd `"$SiteDir`"; npx wrangler login"
    }
    if ($buckets -notmatch '(?m)^name:\s+farplane-media\s*$') {
        $account = if ($who -match 'associated with the email (\S+)') { $Matches[1].TrimEnd('.') } else { 'an unknown account' }
        throw "Wrangler is signed in as $account, which cannot see the farplane-media bucket. In a terminal: cd `"$SiteDir`"; npx wrangler logout; npx wrangler login (choose the Farplane account)"
    }
    Write-Host 'Wrangler can reach farplane-media'
}

# ---- signing preflight --------------------------------------------------------------------------------------
# Everything signing needs, checked before the build so a missing piece stops here in seconds.
if ($Unsigned) {
    Write-Warning 'Building UNSIGNED: Windows will treat this installer as from an unknown publisher. Not for players.'
}
else {
    Step 'Signing preflight'
    # signtool from the newest Windows 10/11 SDK, x64 to match the x64 dlib.
    $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\signtool.exe" -ErrorAction SilentlyContinue |
        Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1 -ExpandProperty FullName
    if (-not $signtool) { throw 'signtool.exe not found. Install the Windows SDK (Visual Studio Installer: Windows 11 SDK).' }

    # The Artifact Signing dlib is a .NET 10 (x64) component.
    $dotnet = Join-Path $env:ProgramFiles 'dotnet\dotnet.exe'
    $runtimes = if (Test-Path $dotnet) { & $dotnet --list-runtimes 2>$null } else { @() }
    if (-not ($runtimes | Where-Object { $_ -match '^Microsoft\.NETCore\.App (\d+)\.' -and [int]$Matches[1] -ge 10 })) {
        throw 'The .NET 10 runtime (x64) is missing. Install it: winget install Microsoft.DotNet.Runtime.10'
    }

    # The dlib, from NuGet into out\cache, pinned to $SigningClientVersion and checked to be Microsoft's.
    $clientDir = Join-Path $root "out\cache\artifactsigning\$SigningClientVersion"
    $dlib = Join-Path $clientDir 'bin\x64\Azure.CodeSigning.Dlib.dll'
    if (-not (Test-Path $dlib)) {
        $pkg = Join-Path $root "out\cache\artifactsigning\client.$SigningClientVersion.nupkg"
        New-Item -ItemType Directory -Force (Split-Path $pkg) | Out-Null
        $id = 'microsoft.artifactsigning.client'
        Invoke-WebRequest -Uri "https://api.nuget.org/v3-flatcontainer/$id/$SigningClientVersion/$id.$SigningClientVersion.nupkg" -OutFile $pkg -UseBasicParsing
        Expand-Archive $pkg $clientDir -Force
        Remove-Item $pkg
    }
    $dsig = Get-AuthenticodeSignature $dlib
    if ($dsig.Status -ne 'Valid' -or $dsig.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') {
        throw "Azure.CodeSigning.Dlib.dll is not validly signed by Microsoft ($($dsig.Status)). Delete $clientDir and run again."
    }

    # Account and profile, from tools\signing.json. The endpoint is the region the signing account was created in.
    if (-not (Test-Path $SigningConfig)) { throw "Signing config not found: $SigningConfig (see docs\signing.md)" }
    $cfg = Get-Content $SigningConfig -Raw | ConvertFrom-Json
    foreach ($k in 'Endpoint', 'CodeSigningAccountName', 'CertificateProfileName') {
        if ([string]::IsNullOrWhiteSpace($cfg.$k)) { throw "$SigningConfig has no $k. Fill it in (see docs\signing.md)." }
    }
    if ($cfg.Endpoint -notmatch '^https://[a-z0-9-]+\.codesigning\.azure\.net/?$') {
        throw "$SigningConfig Endpoint '$($cfg.Endpoint)' is not an Artifact Signing endpoint (https://<region>.codesigning.azure.net)."
    }
    # Signing identity: a service principal from AZURE_CLIENT_ID/SECRET/TENANT_ID when set (CI), else the Azure CLI
    # login. Every other credential type is excluded, so the dlib never stops to prompt or picks a stale cache.
    $metadata = Join-Path $root 'out\cache\artifactsigning\metadata.json'
    [ordered]@{
        Endpoint               = $cfg.Endpoint.TrimEnd('/')
        CodeSigningAccountName = $cfg.CodeSigningAccountName
        CertificateProfileName = $cfg.CertificateProfileName
        ExcludeCredentials     = @('ManagedIdentityCredential', 'WorkloadIdentityCredential', 'SharedTokenCacheCredential',
            'VisualStudioCredential', 'VisualStudioCodeCredential', 'AzurePowerShellCredential',
            'AzureDeveloperCliCredential', 'InteractiveBrowserCredential')
    } | ConvertTo-Json | Set-Content $metadata -Encoding utf8NoBOM
    if (-not $env:AZURE_CLIENT_ID) {
        if (-not (Get-Command az -ErrorAction SilentlyContinue)) {
            throw 'Azure CLI not found. Install it (winget install Microsoft.AzureCLI) and run: az login'
        }
        $null = az account get-access-token --resource https://codesigning.azure.net --output none 2>&1
        if ($LASTEXITCODE -ne 0) { throw 'The Azure CLI is not signed in (or the login expired). Run: az login' }
    }
    Write-Host "Signing as $($cfg.CodeSigningAccountName)/$($cfg.CertificateProfileName) at $($cfg.Endpoint)"
    # The command Inno Setup runs for the installer and uninstaller ($q = a quote, $f = the quoted file name).
    $signArgs = "sign /fd SHA256 /tr http://timestamp.acs.microsoft.com /td SHA256 /dlib `$q$dlib`$q /dmdf `$q$metadata`$q"
}

# Sign files in place, then check each one: a valid signature and a timestamp (the certificate itself lasts 3 days).
function Invoke-Sign([string[]]$files) {
    & $signtool sign /v /fd SHA256 /tr http://timestamp.acs.microsoft.com /td SHA256 /dlib $dlib /dmdf $metadata @files
    if ($LASTEXITCODE -ne 0) { throw "signtool failed ($LASTEXITCODE) on $($files -join ', ')" }
    foreach ($f in $files) { Assert-Signed $f }
}
function Assert-Signed([string]$file) {
    $s = Get-AuthenticodeSignature $file
    if ($s.Status -ne 'Valid') { throw "$file is not validly signed ($($s.Status): $($s.StatusMessage))" }
    if ($null -eq $s.TimeStamperCertificate) { throw "$file is signed but not timestamped" }
    Write-Host "signed: $(Split-Path $file -Leaf)  ($($s.SignerCertificate.GetNameInfo('SimpleName', $false)))"
}

# ---- build and test -----------------------------------------------------------------------------------------
Step 'Build (x86 Release)'
Invoke-Vc 'cmake --preset x86-Release'
Invoke-Vc 'cmake --build --preset x86-Release'

Step 'Tests'
Invoke-Vc 'cmake --build --preset x86-Release --target tests' # every add_test, and test_gearswap
Invoke-Vc 'ctest --test-dir out\build\x86-Release --output-on-failure'
Invoke-Vc 'out\build\x86-Release\test_gearswap.exe'

# The runtime the DLL was built against: the player's must be this new or newer (VCToolsVersion 14.44.x -> 44).
$toolset = ((cmd /c "`"$vcvars`" x86 >nul 2>nul && set VCToolsVersion") -replace '^VCToolsVersion=', '').Trim().TrimEnd('\')
$vcMinor = [int]($toolset.Split('.')[1])

# ---- stage --------------------------------------------------------------------------------------------------
Step 'Stage the files'
$stage = Join-Path $root "out\stage\$version"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
$dll = Join-Path $root 'bin\FarplaneUI.dll'
New-Item -ItemType Directory -Force "$stage\plugins" | Out-Null
Copy-Item $dll "$stage\plugins\FarplaneUI.dll"

$assets = git ls-files -z -- assets | ForEach-Object { $_ -split "`0" } | Where-Object { $_ }
foreach ($a in $assets) {
    $dst = Join-Path "$stage\resources\farplaneui" ($a.Substring('assets/'.Length) -replace '/', '\')
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($dst)) | Out-Null
    [IO.File]::Copy((Join-Path $root $a), $dst, $true)
}
Copy-Item -Recurse (Join-Path $root 'installer\payload\polplugins') "$stage\polplugins"

# The DLL players get is the signed copy in the stage (bin\FarplaneUI.dll stays as built). Hash it after signing.
$stagedDll = "$stage\plugins\FarplaneUI.dll"
if (-not $Unsigned) {
    Step 'Sign the plugin'
    Invoke-Sign @($stagedDll)
}
$dllSha = (Get-FileHash $stagedDll -Algorithm SHA256).Hash
# This version's section of CHANGELOG.md ("## <version>" up to the next "## "): the guide's "What's new". No section, no release.
$changelog = Join-Path $root 'CHANGELOG.md'
$changeLines = [IO.File]::ReadAllText($changelog).Replace("`r`n", "`n").Split("`n")
$start = [Array]::IndexOf($changeLines, "## $version")
if ($start -lt 0) { throw "CHANGELOG.md has no '## $version' section. Write what changed before releasing." }
$end = $start + 1
while ($end -lt $changeLines.Count -and -not $changeLines[$end].StartsWith('## ')) { $end++ }
$changes = ($changeLines[($start + 1)..($end - 1)] -join "`n").Trim()
if ($changes.Length -eq 0) { throw "CHANGELOG.md's '## $version' section is empty." }
# The two versions below it, each under "### Changes in <v>" with its own ### headings one level down.
$earlier = New-Object Collections.Generic.List[string]
$count = 0
for ($i = $end; $i -lt $changeLines.Count -and $count -lt 2; ) {
    if (-not $changeLines[$i].StartsWith('## ')) { $i++; continue }
    $v = $changeLines[$i].Substring(3).Trim()
    $j = $i + 1
    while ($j -lt $changeLines.Count -and -not $changeLines[$j].StartsWith('## ')) { $j++ }
    $body = ($changeLines[($i + 1)..($j - 1)] | ForEach-Object { if ($_.StartsWith('### ')) { '#' + $_ } else { $_ } }) -join "`n"
    $earlier.Add("### Changes in $v`n`n$($body.Trim())")
    $count++
    $i = $j
}
$earlierText = if ($earlier.Count -gt 0) { $earlier -join "`n`n" } else { '' }
$fill = @{ '{{VERSION}}' = $version; '{{VERSION_SHOWN}}' = $shown; '{{RELEASED}}' = $Released; '{{SETUP_FILE}}' = $setupName; '{{DLL_SHA256}}' = $dllSha; '{{CHANGES}}' = $changes; '{{EARLIER_CHANGES}}' = $earlierText }
function Expand-Template([string]$path) {
    $text = [IO.File]::ReadAllText($path)
    foreach ($k in $fill.Keys) { $text = $text.Replace($k, $fill[$k]) }
    if ($text -match '\{\{[A-Z_]+\}\}') { throw "Unfilled placeholder $($Matches[0]) in $path" }
    return $text
}
$utf8 = New-Object Text.UTF8Encoding($false)
New-Item -ItemType Directory -Force "$stage\docs\FarplaneUI" | Out-Null
$guide = Expand-Template (Join-Path $root 'installer\FarplaneUI-Install-Guide.md')
[IO.File]::WriteAllText("$stage\docs\FarplaneUI\README.md", $guide, $utf8)
Copy-Item $changelog "$stage\docs\FarplaneUI\CHANGELOG.md" -Force
[IO.File]::WriteAllText("$stage\docs\FarplaneUI\README.txt", (Expand-Template (Join-Path $root 'installer\README.txt')).Replace("`r`n", "`n").Replace("`n", "`r`n"), $utf8)
Write-Host "$($assets.Count) resource files, $((Get-ChildItem -Recurse -File "$stage\polplugins").Count) DAT overlay files"

# ---- Visual C++ runtime -------------------------------------------------------------------------------------
Step 'Visual C++ runtime (x86)'
$redist = Join-Path $root 'out\cache\vc_redist.x86.exe'
if (-not (Test-Path $redist) -or (Get-Item $redist).LastWriteTime -lt (Get-Date).AddDays(-30)) {
    New-Item -ItemType Directory -Force (Split-Path $redist) | Out-Null
    Invoke-WebRequest -Uri 'https://aka.ms/vs/17/release/vc_redist.x86.exe' -OutFile $redist -UseBasicParsing
}
$sig = Get-AuthenticodeSignature $redist
if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') {
    throw "vc_redist.x86.exe is not validly signed by Microsoft ($($sig.Status))"
}
$redistVer = (Get-Item $redist).VersionInfo.FileVersion
if ([int]($redistVer.Split('.')[1]) -lt $vcMinor) { throw "vc_redist.x86.exe $redistVer is older than the build tools ($toolset)" }
Write-Host "vc_redist.x86.exe $redistVer; the plugin needs 14.$vcMinor or newer"

# ---- installer ----------------------------------------------------------------------------------------------
Step 'Installer'
New-Item -ItemType Directory -Force $outDir | Out-Null
$isccArgs = @('/Q', "/DAppVersion=$version", "/DStageDir=$stage", "/DOutputDir=$outDir", "/DVcRedist=$redist", "/DVcMinMinor=$vcMinor")
# Signed builds: Inno Setup signs the uninstaller it embeds and the finished installer with this command.
if (-not $Unsigned) { $isccArgs += @('/DSigned', "/Sartifactsigning=`$q$signtool`$q $signArgs `$f") }
& $iscc @isccArgs (Join-Path $root 'installer\FarplaneUI.iss')
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed ($LASTEXITCODE)" }
$setup = Join-Path $outDir $setupName
if (-not $Unsigned) { Assert-Signed $setup }
$setupSha = (Get-FileHash $setup -Algorithm SHA256).Hash
$setupBytes = (Get-Item $setup).Length
[IO.File]::WriteAllText((Join-Path $outDir 'SHA256SUMS.txt'), "$setupSha  $setupName`r`n$dllSha  plugins/FarplaneUI.dll`r`n", [Text.Encoding]::ASCII)
[IO.File]::WriteAllText((Join-Path $outDir 'FarplaneUI-Install-Guide.md'), $guide, $utf8)
Write-Host ("{0}  {1:N1} MB  {2}" -f $setupName, ($setupBytes / 1MB), $setupSha)

if (-not $Publish) {
    Write-Host "`nBuilt $setup. Run with -Publish to put it on $SiteUrl." -ForegroundColor Green
    return
}

# ---- publish ------------------------------------------------------------------------------------------------
Step "Publish to $SiteUrl"
$SiteDir = (Resolve-Path $SiteDir).Path
$lib = Join-Path $SiteDir 'lib\farplaneui.js'
if (-not (Test-Path $lib)) { throw "Site not found: $lib" }
$key = "releases/farplaneui/$setupName"

Push-Location $SiteDir
try {
    Write-Host "Uploading to R2: farplane-media/$key"
    npx wrangler r2 object put "farplane-media/$key" --file $setup --content-type application/vnd.microsoft.portable-executable --remote
    if ($LASTEXITCODE -ne 0) { throw 'R2 upload failed' }

    $js = [IO.File]::ReadAllText($lib)
    $oldKey = if ($js -match '(?m)^\s*key\s*:\s*"([^"]+)"') { $Matches[1] } else { $null }
    $set = @{ version = "`"$version`""; released = "`"$Released`""; file = "`"$setupName`""; key = "`"$key`""; bytes = "$setupBytes"; sha256 = "`"$setupSha`"" }
    foreach ($f in $set.Keys) {
        $pattern = "(?m)^(\s*$f\s*:\s*)[^,\r\n]+,"
        if ($js -notmatch $pattern) { throw "lib\farplaneui.js has no '${f}:' line" }
        $js = [regex]::Replace($js, $pattern, { param($mm) $mm.Groups[1].Value + $set[$f] + ',' })
    }
    [IO.File]::WriteAllText($lib, $js, $utf8)
    Write-Host 'lib\farplaneui.js updated'

    python (Join-Path $root 'tools\guide_html.py') (Join-Path $outDir 'FarplaneUI-Install-Guide.md') (Join-Path $SiteDir 'site\portal\farplaneui-guide.html') "release/$version"
    if ($LASTEXITCODE -ne 0) { throw 'Guide page generation failed' }

    npm run deploy
    if ($LASTEXITCODE -ne 0) { throw 'Site deploy failed' }
}
finally { Pop-Location }

Step 'Check'
$latest = $null
for ($i = 0; $i -lt 12 -and ($null -eq $latest -or $latest.version -ne $version); $i++) {
    Start-Sleep -Seconds 5
    try { $latest = Invoke-RestMethod "$SiteUrl/api/farplaneui/latest?t=$([DateTime]::UtcNow.Ticks)" } catch { $latest = $null }
}
if ($null -eq $latest -or $latest.version -ne $version) { throw "$SiteUrl/api/farplaneui/latest does not report $version yet" }
Write-Host "$SiteUrl/api/farplaneui/latest reports $($latest.version). Published." -ForegroundColor Green

if ($oldKey -and $oldKey -ne $key) {
    Write-Host "`nThe previous download is still in R2. Once the new one is checked, delete it (from $SiteDir):"
    Write-Host "  npx wrangler r2 object delete farplane-media/$oldKey --remote"
}
