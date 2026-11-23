param(
    [switch]$Installer,                         # also compile installer\sfxt-ember.iss (needs Inno Setup 6)
    [string]$SignThumbprint = $env:SFXT_SIGN_THUMBPRINT   # a code-signing certificate in the store, if there is one
)
# Packs a build (scripts\build.ps1) into dist\:
#   sfxt-ember-<version>.zip          sfxt-ember-launcher.exe, Ember's xlive.dll (the launcher gives it to the game),
#                                     SfxtSidecar.dll and the DLLs it loads (GGPO, fmt, spdlog,
#                                     zlib1, sentry), sfxt-bridge.exe, crashpad_handler.exe and crashpad_wer.dll,
#                                     README.txt, LICENSE, notices, assets\brand\ (the Steam pictures install-linux.sh
#                                     gives its shortcut, and the icon the installer wears), linux\ (install-linux.sh and
#                                     steam-shortcut.py: run from there on Linux or a Steam Deck, they install this
#                                     package; LINUX.md), Install-DropIn.ps1 and PORTABLE.md (the portable
#                                     drop-in start):
#                                     a folder of its own, nothing in the game's
#   sfxt-ember-<version>-symbols.zip  every binary the zip ships (Ember's and the DLLs it carries) with its own .pdb,
#                                     each pair checked by debug id (PdbIdentity.psm1), and symbols.json naming them:
#                                     what scripts\upload-symbols.ps1 sends to Bugsink for the crash reports (CR)
#   sfxt-ember-<version>-setup.exe    with -Installer
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root 'out'
$dist = Join-Path $root 'dist'
# The built version (with a nightly's suffix), else the project's.
$versionFile = "$build\sfxt\generated\version.txt"
$version = if (Test-Path $versionFile) { (Get-Content $versionFile -Raw).Trim() } else { (Select-String -Path "$root\CMakeLists.txt" -Pattern 'set\(SFXT_VERSION "([0-9.]+)"\)').Matches[0].Groups[1].Value }
$name = "sfxt-ember-$version"
$stage = Join-Path $dist $name
# Earlier packages go first: CI keeps its work folder, and its artifact globs (dist\sfxt-ember-*) would otherwise
# carry every older zip and symbols zip along with this one.
if (Test-Path $dist) { Get-ChildItem $dist -Filter 'sfxt-ember-*' | Remove-Item -Recurse -Force }

$out = "$build\sfxt"
$sidecar = Get-Item "$out\SfxtSidecar.dll" -ErrorAction SilentlyContinue
$launcher = Get-Item "$out\SfxtLauncher.exe" -ErrorAction SilentlyContinue
$xlive = Get-Item "$out\xlive.dll" -ErrorAction SilentlyContinue
$bridge = Get-Item "$build\bridge\release\sfxt-bridge.exe" -ErrorAction SilentlyContinue
$crashpad = Get-ChildItem "$build\vcpkg_installed" -Recurse -Filter crashpad_handler.exe -ErrorAction SilentlyContinue | Select-Object -First 1
foreach ($f in $sidecar, $launcher, $xlive, $bridge, $crashpad) { if (-not $f) { throw 'build first: scripts\build.ps1' } }
# The DLLs vcpkg copied beside the sidecar (its imports) and xlive.dll; not the launcher's injected copy.
$dlls = Get-ChildItem $out -Filter *.dll | Where-Object { $_.Name -ne 'SfxtSidecar.run.dll' }

if (Test-Path $stage) { Move-Item $stage "$stage-old-$(Get-Date -Format yyyyMMddHHmmss)" }
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item $launcher.FullName "$stage\sfxt-ember-launcher.exe"
Copy-Item ($dlls.FullName + $bridge.FullName + $crashpad.FullName) $stage
Copy-Item "$root\LICENSE" "$stage\LICENSE.txt"
Copy-Item "$root\THIRD_PARTY_NOTICES.md" "$stage\THIRD_PARTY_NOTICES.txt"
Copy-Item "$root\docs\PLAYER_README.txt" "$stage\README.txt"
# The Steam entry's pictures for install-linux.sh, which looks for them in the package's assets\brand.
New-Item -ItemType Directory -Force "$stage\assets\brand" | Out-Null
Copy-Item ('icon', 'wide', 'portrait', 'hero', 'logo' | ForEach-Object { "$root\assets\brand\sfxt-ember-$_.png" }) "$stage\assets\brand"
Copy-Item "$root\assets\brand\sfxt-ember.ico" "$stage\assets\brand"
# The Linux/Steam Deck installer, which installs the package around it (docs\guides\LINUX.md). LF endings as in git
# (.gitattributes): bash refuses a script with CR in it.
New-Item -ItemType Directory -Force "$stage\linux" | Out-Null
foreach ($f in 'install-linux.sh', 'steam-shortcut.py') {
    $bytes = [IO.File]::ReadAllBytes("$root\scripts\linux\$f")
    if ($bytes -contains 13) { throw "scripts\linux\$f has CR line endings; check it out with the repository's .gitattributes" }
    [IO.File]::WriteAllBytes("$stage\linux\$f", $bytes)
}
Copy-Item "$root\docs\guides\LINUX.md" "$stage\linux\LINUX.md"
# The portable drop-in start (docs\guides\PORTABLE.md): its installer, run from this folder, puts Ember's xlive.dll and
# ember.ini in the game folder beside it.
Copy-Item "$root\scripts\portable\Install-DropIn.ps1" $stage
Copy-Item "$root\docs\guides\PORTABLE.md" "$stage\PORTABLE.md"
# The Ember SFxT Patch (SfxtPatch.exe, sfxt_patch.py, patch\manifest.json and deltas): no game files, checked there.
& "$root\scripts\patch\New-EmberPatchPackage.ps1" -Stage $stage -Tool "$out\SfxtPatch.exe"

if ($SignThumbprint) {
    $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin" -Recurse -Filter signtool.exe | Where-Object { $_.FullName -match '\\x64\\' } | Select-Object -Last 1
    foreach ($f in Get-ChildItem $stage -Include *.exe, *.dll -Recurse) {
        & $signtool.FullName sign /sha1 $SignThumbprint /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 $f.FullName
        if ($LASTEXITCODE) { throw "signing $($f.Name) failed" }
    }
}

$zip = Join-Path $dist "$name.zip"
Compress-Archive -Path "$stage\*" -DestinationPath $zip -Force
# The symbols (CR): each .exe and .dll of the package beside the PDB it names, found in the build folders and vcpkg's,
# and checked to be that link's. Ember's own binaries must have theirs; a third-party one without a PDB is listed in
# symbols.json as missing.
Import-Module "$PSScriptRoot\PdbIdentity.psm1" -Force
$triplet = (Get-Content "$build\CMakeCache.txt" -ErrorAction SilentlyContinue | Where-Object { $_ -match '^VCPKG_TARGET_TRIPLET:' }) -replace '^[^=]*=', ''
$symbolDirs = @($out, "$build\bridge\release")
if ($triplet) { $symbolDirs += "$build\vcpkg_installed\$triplet\bin", "$build\vcpkg_installed\$triplet\tools\sentry-native" }
$ours = 'SfxtSidecar.dll', 'xlive.dll', 'sfxt-ember-launcher.exe', 'sfxt-bridge.exe', 'SfxtPatch.exe'
$symbolStage = Join-Path $dist "$name-symbols"
if (Test-Path $symbolStage) { Move-Item $symbolStage "$symbolStage-old-$(Get-Date -Format yyyyMMddHHmmss)" }
New-Item -ItemType Directory -Force $symbolStage | Out-Null
$symbolFiles = @(); $missing = @()
foreach ($bin in Get-ChildItem $stage -Recurse -Include *.exe, *.dll) {
    $pdb = Find-Pdb $bin.FullName $symbolDirs
    if (-not $pdb) {
        if ($bin.Name -in $ours) { throw "no PDB for $($bin.Name) (it names $((Get-PeDebugInfo $bin.FullName).PdbName))" }
        $missing += $bin.Name
        continue
    }
    $m = Assert-PdbMatch $bin.FullName $pdb
    foreach ($leaf in $bin.Name, (Split-Path $pdb -Leaf)) { if (Test-Path (Join-Path $symbolStage $leaf)) { throw "two binaries of the package are both named $leaf" } }
    Copy-Item $bin.FullName, $pdb $symbolStage
    $symbolFiles += [ordered]@{ binary = $bin.Name; pdb = Split-Path $pdb -Leaf; debug_id = $m.DebugId; code_id = $m.CodeId; machine = $m.Machine }
}
[ordered]@{ release = "sfxt-ember@$version"; files = $symbolFiles; missing = $missing } | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $symbolStage 'symbols.json')
Compress-Archive -Path "$symbolStage\*" -DestinationPath (Join-Path $dist "$name-symbols.zip") -Force
Write-Host "symbols: $($symbolFiles.Count) binaries with their PDBs$(if ($missing) { "; no PDB for $($missing -join ', ')" })"
Write-Host "packed $zip"

if ($Installer) {
    $iscc = Get-ChildItem "${env:ProgramFiles(x86)}\Inno Setup 6", "$env:ProgramFiles\Inno Setup 6", "$env:LOCALAPPDATA\Programs\Inno Setup 6" -Filter ISCC.exe -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $iscc) { throw 'Inno Setup 6 not found (winget install JRSoftware.InnoSetup)' }
    & $iscc.FullName "/DPackageDir=$stage" "/DAppVersion=$version" "/O$dist" "$root\installer\sfxt-ember.iss"
    if ($LASTEXITCODE) { throw 'the installer did not compile' }
    if ($SignThumbprint) {
        & $signtool.FullName sign /sha1 $SignThumbprint /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 "$dist\$name-setup.exe"
    }
    Write-Host "packed $dist\$name-setup.exe"
}
Get-ChildItem $dist -File -Filter "$name*" | Where-Object { $_.Name -notmatch 'SHA256SUMS|-symbols' } | Get-FileHash -Algorithm SHA256 | ForEach-Object { "{0}  {1}" -f $_.Hash, (Split-Path $_.Path -Leaf) } | Set-Content "$dist\$name-SHA256SUMS.txt"
