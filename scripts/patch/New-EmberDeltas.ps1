param(
    [string]$Steam = 'D:\SteamLibrary\steamapps\common\Street Fighter X Tekken',
    [string]$Retail14 = 'D:\sfxt-re\extract\community-patch-1.2\app',                                  # SFTK.exe 13d70093
    [string]$Fix = 'D:\GAMES\Street Fighter X Tekken PC Fix v1.1\Street Fighter X Tekken',             # the target
    [string]$Tool = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'out-patch\SfxtPatch.exe'),
    [string]$Out = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'patch\deltas')
)
# Makes the Ember deltas committed in patch\deltas (developer side, needs the reference installs; reads them
# only). Only deltas whose added bytes are the community's own edits go in: the XLLN quick patch's two exe
# bytes and the DLC-character unlock flags ('dlc_b' -> 'default'). Every delta's added bytes are printed for
# review; a delta that would carry game content (new models, the PS3 characters' tables) is not made.
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Out | Out-Null
$deltas = @(
    @{ base = "$Retail14\SFTK.exe"; target = "$Fix\SFTK.exe"; name = 'SFTK.exe.13d70093-fc1d9604.edl' }
    @{ base = "$Steam\resource\CMN\boot\game\const.lua"; target = "$Fix\resource\CMN\boot\game\const.lua"; name = 'resource.CMN.boot.game.const.lua.edl' }
    @{ base = "$Steam\patch\CMN\boot\game\const.lua"; target = "$Fix\patch\CMN\boot\game\const00.lua"; name = 'patch.CMN.boot.game.const00.lua.edl' }
)
foreach ($d in $deltas) {
    $file = Join-Path $Out $d.name
    & $Tool make-delta $d.base $d.target $file | Out-Null
    if ($LASTEXITCODE) { throw "make-delta failed for $($d.name)" }
    # The added bytes (ADD ops): what the delta carries that the player's own file does not have.
    $bytes = [IO.File]::ReadAllBytes($file)
    $at = 84; $added = [System.Collections.Generic.List[byte]]::new(); $copies = 0
    while ($bytes[$at] -ne 0) {
        if ($bytes[$at] -eq 1) { $at += 13; $copies++ }
        else { $n = [BitConverter]::ToUInt32($bytes, $at + 1); $added.AddRange([byte[]]$bytes[($at + 5)..($at + 4 + $n)]); $at += 5 + $n }
    }
    $text = -join ($added | ForEach-Object { if ($_ -ge 32 -and $_ -lt 127) { [char]$_ } else { '\x{0:x2}' -f $_ } })
    Write-Host ("{0}: {1} bytes, {2} copies, {3} added bytes: {4}" -f $d.name, $bytes.Length, $copies, $added.Count, $text)
}
