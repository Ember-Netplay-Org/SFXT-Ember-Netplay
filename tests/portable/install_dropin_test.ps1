#Requires -Version 7.2
# SfxtDropInInstall: scripts/portable/Install-DropIn.ps1 on made-up portable folders (no game). The game exe is random
# bytes listed in a made-up patch manifest, SfxtPatch is a stand-in .cmd, and the DLLs are the drop-in test's
# stand-ins (tests/xlive/dropin.cmake): Ember's xlive.dll and sidecar (SfxtProbeSidecar: Ember's version resource, no
# forwarders), a sidecar of another version, and an XLiveLessNess xlive.dll (its version resource). The build's own
# xlive.dll is checked for the compat forwarders: refused while it has them (BUILD_PLAN D23), installed once it has none.
# XLiveLessNess stays: its xlive.dll becomes xlive.xlln.dll and its folder is not touched; the repair moves DLC packs an
# older drop-in put in <Ember>\dlc back to XLiveLessNess\dlc.
# Each run of the script is a child process, as a player's; one runs under Windows PowerShell 5.1 too.
param(
    [Parameter(Mandatory)][string]$Xlive,
    [Parameter(Mandatory)][string]$FakeEmber,
    [Parameter(Mandatory)][string]$FakeEmberOld,
    [Parameter(Mandatory)][string]$FakeXlln,
    [Parameter(Mandatory)][string]$Work
)
$ErrorActionPreference = 'Stop'
$script = Join-Path $PSScriptRoot '..\..\scripts\portable\Install-DropIn.ps1'
$failures = 0

function Check([bool]$Ok, [string]$What) {
    if ($Ok) { return }
    $script:failures++
    Write-Host "FAIL: $What"
}

function Get-Sha([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }

# Every file under a folder with its size and hash: what "nothing changed" compares.
function Get-Snapshot([string]$Dir) {
    (Get-ChildItem -LiteralPath $Dir -Recurse -Force -File | Sort-Object FullName |
        ForEach-Object { "$($_.FullName.Substring($Dir.Length)) $($_.Length) $(Get-Sha $_.FullName)" }) -join "`n"
}

function New-Bytes([int]$Size, [int]$Seed) {
    $bytes = [byte[]]::new($Size)
    [Random]::new($Seed).NextBytes($bytes)
    $bytes
}

# <Work>\<name>: the game folder as XLiveLessNess's Community Fix leaves it, and an Ember release folder.
function New-Layout([string]$Name) {
    $root = Join-Path $Work $Name
    if (Test-Path $root) { Remove-Item $root -Recurse -Force }
    $game = Join-Path $root 'Street Fighter X Tekken'
    $ember = Join-Path $root 'SFxT Ember'
    foreach ($d in "$game\XLiveLessNess\modules", "$game\XLiveLessNess\logs", "$game\XLiveLessNess\dlc\43430FA5\Pack_000-099",
        "$game\resource", "$ember\patch") { New-Item -ItemType Directory -Force $d | Out-Null }
    [IO.File]::WriteAllBytes("$game\SFTK.exe", (New-Bytes 1200000 1))
    [IO.File]::WriteAllText("$game\SFTK.exe.cfg", "<cfg/>")
    [IO.File]::WriteAllText("$game\resource\data.arc", 'game data')
    Copy-Item $FakeXlln "$game\xlive.dll"
    [IO.File]::WriteAllText("$game\xlive.lib", "__imp_?XLLNDebugLog@@YGIIPBD@Z")
    [IO.File]::WriteAllText("$game\xlive.pdb", "XLLN_STAT_COLUMN_DEF")
    [IO.File]::WriteAllText("$game\XLiveLessNess\xlln-config-1.ini", '[xlln]')
    [IO.File]::WriteAllText("$game\XLiveLessNess\modules\xlln-upnp.dll", 'module')
    [IO.File]::WriteAllText("$game\XLiveLessNess\logs\xlln-debug-1.log", 'log')
    [IO.File]::WriteAllText("$game\XLiveLessNess\dlc\43430FA5\Pack_000-099\content.xbx", 'pack')
    Copy-Item $FakeEmber "$ember\xlive.dll"
    Copy-Item $FakeEmber "$ember\SfxtSidecar.dll"
    $manifest = @{ executables = @(@{ sha256 = (Get-Sha "$game\SFTK.exe"); size = 1200000; name = 'stand-in SFTK.exe'; build = 'Community Fix v1.1'; supported = $true }) }
    [IO.File]::WriteAllText("$ember\patch\manifest.json", ($manifest | ConvertTo-Json -Depth 4))
    # SfxtPatch verify's stand-in: exit %FAKE_VERIFY% (0 when unset), and say so.
    [IO.File]::WriteAllText("$ember\verify.cmd", "@echo off`r`necho stand-in SfxtPatch %*`r`nif `"%FAKE_VERIFY%`"==`"`" exit /b 0`r`nexit /b %FAKE_VERIFY%`r`n")
    [pscustomobject]@{ Root = $root; Game = $game; Ember = $ember }
}

function Invoke-Install($Layout, [string[]]$More = @(), [string]$Shell = 'pwsh') {
    $out = & $Shell -NoProfile -ExecutionPolicy Bypass -File $script -Root $Layout.Root -PatchTool "$($Layout.Ember)\verify.cmd" @More 2>&1
    [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($out | Out-String) }
}

function Has($Run, [string]$Text) { $Run.Text.Contains($Text) }

New-Item -ItemType Directory -Force $Work | Out-Null
$emberSha = Get-Sha $FakeEmber
$xllnSha = Get-Sha $FakeXlln

# A dry run lists everything and changes nothing.
$l = New-Layout 'dry'
$before = Get-Snapshot $l.Root
$gameBefore = Get-Snapshot $l.Game
$xllnBefore = Get-Snapshot "$($l.Game)\XLiveLessNess"
$r = Invoke-Install $l
Check ($r.Code -eq 0) "dry run exit $($r.Code): $($r.Text)"
foreach ($line in "keep XLiveLessNess's xlive.dll as xlive.xlln.dll", "copy Ember's xlive.dll", 'write ember.ini (EmberDir=..\SFxT Ember)', 'a dry run') {
    Check (Has $r $line) "dry run does not say '$line': $($r.Text)"
}
foreach ($line in 'remove', 'move the DLC packs', 'repair') { Check (-not (Has $r $line)) "dry run says '$line': $($r.Text)" }
Check ((Get-Snapshot $l.Root) -eq $before) 'dry run changed files'

# Run from the Ember folder (as the release zip ships it), -Root is that folder's parent.
$from = New-Layout 'from-ember'
Copy-Item $script "$($from.Ember)\Install-DropIn.ps1"
$out = & pwsh -NoProfile -ExecutionPolicy Bypass -File "$($from.Ember)\Install-DropIn.ps1" -PatchTool "$($from.Ember)\verify.cmd" 2>&1 | Out-String
Check ($LASTEXITCODE -eq 0 -and $out.Contains("install in $($from.Game)") -and $out.Contains('a dry run')) "from the Ember folder: $out"

# -Force: XLiveLessNess's xlive.dll kept as xlive.xlln.dll, its folder and other files untouched, Ember's xlive.dll and
# ember.ini in, the game untouched. Again: nothing.
$gameSha = Get-Sha "$($l.Game)\SFTK.exe"
$r = Invoke-Install $l @('-Force')
Check ($r.Code -eq 0) "install exit $($r.Code): $($r.Text)"
Check ((Get-Sha "$($l.Game)\xlive.dll") -eq $emberSha) "install: xlive.dll is not Ember's"
Check ((Get-Sha "$($l.Game)\xlive.xlln.dll") -eq $xllnSha) "install: xlive.xlln.dll is not XLiveLessNess's"
Check ((Get-Content "$($l.Game)\ember.ini") -contains 'EmberDir=..\SFxT Ember') 'install: ember.ini has no EmberDir=..\SFxT Ember'
Check ((Get-Snapshot "$($l.Game)\XLiveLessNess") -eq $xllnBefore) 'install changed the XLiveLessNess folder'
Check (-not (Test-Path "$($l.Ember)\dlc")) 'install made an Ember dlc folder'
foreach ($kept in 'xlive.lib', 'xlive.pdb') { Check (Test-Path "$($l.Game)\$kept") "install removed $kept" }
Check ((Get-Sha "$($l.Game)\SFTK.exe") -eq $gameSha) 'install changed SFTK.exe'
Check (Has $r 'stand-in SfxtPatch verify --game') "install did not run SfxtPatch verify: $($r.Text)"
$installed = Get-Snapshot $l.Root
$r = Invoke-Install $l @('-Force')
Check ($r.Code -eq 0 -and (Has $r 'Nothing to do')) "second install: $($r.Text)"
Check ((Get-Snapshot $l.Root) -eq $installed) 'second install changed files'

# A newer release in the Ember folder: the game folder's xlive.dll is updated, ember.ini kept.
Add-Content "$($l.Game)\ember.ini" 'Portable=0'
Copy-Item $FakeEmberOld "$($l.Ember)\xlive.dll" -Force
Copy-Item $FakeEmberOld "$($l.Ember)\SfxtSidecar.dll" -Force
$r = Invoke-Install $l @('-Force')
Check ($r.Code -eq 0 -and (Has $r "update Ember's xlive.dll") -and (Has $r 'ember.ini is kept')) "update: $($r.Text)"
Check ((Get-Sha "$($l.Game)\xlive.dll") -eq (Get-Sha $FakeEmberOld)) 'update: xlive.dll not replaced'
Check ((Get-Content "$($l.Game)\ember.ini") -contains 'Portable=0') 'update rewrote ember.ini'

# Uninstall: Ember's files out, xlive.xlln.dll back to xlive.dll: the game folder exactly as before. Again: nothing.
$r = Invoke-Install $l @('-Uninstall')
Check ($r.Code -eq 0 -and (Has $r 'a dry run') -and (Test-Path "$($l.Game)\ember.ini")) "uninstall dry run: $($r.Text)"
$r = Invoke-Install $l @('-Uninstall', '-Force')
Check ($r.Code -eq 0 -and (Has $r 'rename xlive.xlln.dll back to xlive.dll')) "uninstall exit $($r.Code): $($r.Text)"
Check ((Get-Sha "$($l.Game)\xlive.dll") -eq $xllnSha -and -not (Test-Path "$($l.Game)\xlive.xlln.dll")) "uninstall: xlive.dll is not XLiveLessNess's again"
Check ((Get-Snapshot $l.Game) -eq $gameBefore) 'uninstall did not restore the game folder exactly'
Check (-not (Has $r 'reinstall it from its own package')) "uninstall says XLiveLessNess is gone: $($r.Text)"
$r = Invoke-Install $l @('-Uninstall', '-Force')
Check ($r.Code -eq 0 -and (Has $r 'Nothing to do')) "second uninstall: $($r.Text)"

# -KeepXlln (the old opt-in, now what always happens) is still accepted; uninstall puts it back exactly. Windows
# PowerShell 5.1.
$l = New-Layout 'keep'
$before = Get-Snapshot $l.Root
$r = Invoke-Install $l @('-KeepXlln', '-Force') 'powershell'
Check ($r.Code -eq 0) "keep (Windows PowerShell) exit $($r.Code): $($r.Text)"
Check ((Get-Sha "$($l.Game)\xlive.xlln.dll") -eq $xllnSha -and (Get-Sha "$($l.Game)\xlive.dll") -eq $emberSha) 'keep: xlive.xlln.dll / xlive.dll wrong'
Check ((Test-Path "$($l.Game)\XLiveLessNess\modules\xlln-upnp.dll") -and (Test-Path "$($l.Game)\xlive.pdb")) 'keep removed XLiveLessNess files'
$r = Invoke-Install $l @('-Uninstall', '-Force') 'powershell'
Check ($r.Code -eq 0) "keep uninstall exit $($r.Code): $($r.Text)"
Check ((Get-Snapshot $l.Root) -eq $before) "keep: uninstall did not restore the folder exactly"

# Repair: a game folder an older drop-in left (Ember's xlive.dll and ember.ini, no XLiveLessNess, the DLC packs in
# <Ember>\dlc). A dry run changes nothing; install moves the packs back to XLiveLessNess\dlc; uninstall then says
# XLiveLessNess must come from its own package. Windows PowerShell 5.1 for the move too.
function New-OldDropIn([string]$Name) {
    $l = New-Layout $Name
    Move-Item "$($l.Game)\XLiveLessNess\dlc" "$($l.Ember)\dlc"
    Remove-Item "$($l.Game)\XLiveLessNess", "$($l.Game)\xlive.lib", "$($l.Game)\xlive.pdb" -Recurse -Force
    Copy-Item $FakeEmber "$($l.Game)\xlive.dll" -Force
    [IO.File]::WriteAllText("$($l.Game)\ember.ini", "EmberDir=..\SFxT Ember`r`nPortable=1`r`nEnabled=1`r`n")
    $l
}
$pack = 'dlc\43430FA5\Pack_000-099\content.xbx'
$l = New-OldDropIn 'repair'
$before = Get-Snapshot $l.Root
$r = Invoke-Install $l
Check ($r.Code -eq 0 -and (Has $r 'repair: move the DLC packs back') -and (Get-Snapshot $l.Root) -eq $before) "repair dry run: $($r.Text)"
$r = Invoke-Install $l @('-Force') 'powershell'
Check ($r.Code -eq 0 -and (Has $r 'done: repair: move the DLC packs back')) "repair exit $($r.Code): $($r.Text)"
Check ((Test-Path "$($l.Game)\XLiveLessNess\$pack") -and -not (Test-Path "$($l.Ember)\dlc")) 'repair did not move the DLC packs back'
$r = Invoke-Install $l @('-Force')
Check ($r.Code -eq 0 -and (Has $r 'Nothing to do')) "install after the repair: $($r.Text)"
$r = Invoke-Install $l @('-Uninstall', '-Force')
Check ($r.Code -eq 0 -and (Has $r 'reinstall it from its own package') -and (Test-Path "$($l.Game)\XLiveLessNess\$pack")) "repaired uninstall: $($r.Text)"

# Uninstall repairs too: the packs go back where XLiveLessNess reads them.
$l = New-OldDropIn 'repair-uninstall'
$r = Invoke-Install $l @('-Uninstall', '-Force')
Check ($r.Code -eq 0 -and (Has $r 'done: repair: move the DLC packs back')) "uninstall repair: $($r.Text)"
Check ((Test-Path "$($l.Game)\XLiveLessNess\$pack") -and -not (Test-Path "$($l.Ember)\dlc")) 'uninstall did not move the DLC packs back'

# The Ember folder inside the game folder (EmberDir=SFxT Ember), as an older drop-in left it: run from that folder, it
# finds the game folder and repairs; a fresh one gets EmberDir=SFxT Ember.
function New-Nested([string]$Name) {
    $l = New-OldDropIn $Name
    $inside = Join-Path $l.Game 'SFxT Ember'
    Move-Item $l.Ember $inside
    Copy-Item $script "$inside\Install-DropIn.ps1"
    [pscustomobject]@{ Root = $l.Root; Game = $l.Game; Ember = $inside }
}
$l = New-Nested 'nested'
[IO.File]::WriteAllText("$($l.Game)\ember.ini", "EmberDir=SFxT Ember`r`nPortable=1`r`nEnabled=1`r`n")
$out = & powershell -NoProfile -ExecutionPolicy Bypass -File "$($l.Ember)\Install-DropIn.ps1" -PatchTool "$($l.Ember)\verify.cmd" -Force 2>&1 | Out-String
Check ($LASTEXITCODE -eq 0 -and $out.Contains("install in $($l.Game)") -and $out.Contains('done: repair: move the DLC packs back')) "nested: $out"
Check ((Test-Path "$($l.Game)\XLiveLessNess\$pack") -and -not (Test-Path "$($l.Ember)\dlc")) 'nested: the DLC packs not moved back'
$l = New-Nested 'nested-fresh'
Remove-Item "$($l.Game)\ember.ini"
$out = & pwsh -NoProfile -ExecutionPolicy Bypass -File "$($l.Ember)\Install-DropIn.ps1" -PatchTool "$($l.Ember)\verify.cmd" -Force 2>&1 | Out-String
Check ($LASTEXITCODE -eq 0 -and (Get-Content "$($l.Game)\ember.ini") -contains 'EmberDir=SFxT Ember') "nested, no ember.ini: $out"

# Both dlc folders: both kept, and it says so.
$l = New-Layout 'both-dlc'
Copy-Item "$($l.Game)\XLiveLessNess\dlc" "$($l.Ember)\dlc" -Recurse
$r = Invoke-Install $l @('-Force')
Check ($r.Code -eq 0 -and (Has $r 'both are kept') -and -not (Has $r 'repair')) "both dlc folders: $($r.Text)"
Check ((Test-Path "$($l.Game)\XLiveLessNess\$pack") -and (Test-Path "$($l.Ember)\$pack")) 'both dlc folders: one was removed'

# An xlive.dll that is neither Ember's nor XLiveLessNess's is kept as xlive.pre-ember.dll and put back by uninstall.
$l = New-Layout 'other'
Copy-Item "$env:SystemRoot\SysWOW64\version.dll" "$($l.Game)\xlive.dll" -Force
$before = Get-Snapshot $l.Game
$r = Invoke-Install $l @('-Force')
Check ($r.Code -eq 0 -and (Test-Path "$($l.Game)\xlive.pre-ember.dll")) "other: $($r.Text)"
Check ((Test-Path "$($l.Game)\xlive.pdb") -and (Test-Path "$($l.Game)\XLiveLessNess\dlc\43430FA5")) 'other: XLiveLessNess files removed'
$r = Invoke-Install $l @('-Uninstall', '-Force')
Check ($r.Code -eq 0 -and (Get-Sha "$($l.Game)\xlive.dll") -eq (Get-Sha "$env:SystemRoot\SysWOW64\version.dll")) "other uninstall: $($r.Text)"

# The old stub install (a small SFTK.exe starting SFTK.game.exe) is undone, then the drop-in installed.
$l = New-Layout 'stub'
Rename-Item "$($l.Game)\SFTK.exe" 'SFTK.game.exe'
Copy-Item "$($l.Game)\SFTK.exe.cfg" "$($l.Game)\SFTK.game.exe.cfg"
[IO.File]::WriteAllBytes("$($l.Game)\SFTK.exe", (New-Bytes 67072 2))
$r = Invoke-Install $l @('-Force')
Check ($r.Code -eq 0 -and (Has $r 'undo the old stub install')) "stub: $($r.Text)"
Check ((Get-Sha "$($l.Game)\SFTK.exe") -eq $gameSha) 'stub: SFTK.exe is not the game again'
Check (-not (Test-Path "$($l.Game)\SFTK.game.exe") -and -not (Test-Path "$($l.Game)\SFTK.game.exe.cfg") -and (Test-Path "$($l.Game)\SFTK.exe.cfg")) 'stub: leftovers'
Check ((Get-Sha "$($l.Game)\xlive.dll") -eq $emberSha) 'stub: drop-in not installed'

# Refused, nothing changed: an SFTK.game.exe the manifest does not know, an unknown game exe, a mixed release, data not
# lined up, a missing Ember folder, and (while D23's forwarders are there) the build's own xlive.dll.
function Check-Refused($Layout, [string]$Why, [string]$Expect, [string[]]$More = @()) {
    $before = Get-Snapshot $Layout.Root
    $r = Invoke-Install $Layout (@('-Force') + $More)
    Check ($r.Code -eq 1 -and (Has $r 'refused') -and (Has $r $Expect)) "$Why`: exit $($r.Code), expected '$Expect': $($r.Text)"
    Check ((Get-Snapshot $Layout.Root) -eq $before) "$Why`: files changed"
}
$l = New-Layout 'stub-unknown'
[IO.File]::WriteAllBytes("$($l.Game)\SFTK.game.exe", (New-Bytes 4000 3))
Check-Refused $l 'unknown SFTK.game.exe' 'not a game exe the Ember SFxT Patch knows'
$l = New-Layout 'unknown-exe'
[IO.File]::WriteAllBytes("$($l.Game)\SFTK.exe", (New-Bytes 1200000 4))
Check-Refused $l 'unknown SFTK.exe' 'not a build the Ember SFxT Patch knows'
$l = New-Layout 'mixed'
Copy-Item $FakeEmberOld "$($l.Ember)\SfxtSidecar.dll" -Force
Check-Refused $l 'mixed release' "copy one release's files together"
$l = New-Layout 'patch'
$env:FAKE_VERIFY = '1'
try { Check-Refused $l 'data not lined up' 'does not line up with the Ember SFxT Patch' } finally { $env:FAKE_VERIFY = '' }
$l = New-Layout 'no-ember'
Remove-Item $l.Ember -Recurse -Force
Check-Refused $l 'no Ember folder' 'is missing'
$l = New-Layout 'build'
Copy-Item $Xlive "$($l.Ember)\xlive.dll" -Force
$r = Invoke-Install $l
$compatText = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($Xlive))
if ($compatText.Contains('sfxt_xlive_compat.#')) {
    Check-Refused $l "the build's xlive.dll" 'forwards'
    Check ($r.Text -match 'forwards (\d+) offline ordinals' -and [int]$Matches[1] -gt 0) "the build's xlive.dll: no forwarder count: $($r.Text)"
} else {
    Check ($r.Code -eq 0 -and (Has $r "copy Ember's xlive.dll")) "the build's xlive.dll (no forwarders): $($r.Text)"
}

if ($failures) { Write-Host "SfxtDropInInstall: $failures failed"; exit 1 }
Write-Host 'SfxtDropInInstall: ok'
