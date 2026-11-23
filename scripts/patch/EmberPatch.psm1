# Ember SFxT Patch tooling: census of game folders, the patch manifest, version detection
# (docs/design/patch/EMBER_PATCH.md). Nothing here writes into a game folder.
#
#   Import-Module scripts\patch\EmberPatch.psm1
# This is the build/dev side (census, manifest, package); the players' side is SfxtPatch.exe and the launcher
# (src/sfxt/patch), which read the manifest this writes.
#   Get-SfxtInventory -Root '<game>' | Export-Csv census.csv   # the census (docs/design/patch/VERSIONS.md)
#   scripts\patch\Build-EmberManifest.ps1                     # patch\manifest.json from the census
#   $m = Read-EmberManifest; Get-SfxtVersion -Game '<game folder>' -Manifest $m -Quick
Set-StrictMode -Version Latest

$script:DefaultManifest = Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'patch\manifest.json'

# Paths are compared the way Windows opens them: case-insensitive, backslashes, relative to the game folder.
function ConvertTo-SfxtKey([string]$Path) { $Path.Replace('/', '\').TrimStart('\').ToLowerInvariant() }

function Get-SfxtFileHash([string]$Path) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $stream = [System.IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
    try { [Convert]::ToHexString($sha.ComputeHash($stream)).ToLowerInvariant() } finally { $stream.Dispose(); $sha.Dispose() }
}

function Get-SfxtInventory {
    <# Every file under Root: path (relative), size, sha256. Read-only. #>
    param([Parameter(Mandatory)][string]$Root, [string[]]$Under = @(), [int]$Throttle = 6)
    $base = (Resolve-Path -LiteralPath $Root).Path.TrimEnd('\') + '\'
    $dirs = if ($Under) { $Under | ForEach-Object { Join-Path $base $_ } | Where-Object { Test-Path -LiteralPath $_ } } else { @($base) }
    $files = foreach ($d in $dirs) { Get-ChildItem -LiteralPath $d -Recurse -File -Force }
    $files | ForEach-Object -ThrottleLimit $Throttle -Parallel {
        $sha = [System.Security.Cryptography.SHA256]::Create()
        $stream = [System.IO.File]::Open($_.FullName, 'Open', 'Read', 'ReadWrite')
        try { $hash = [Convert]::ToHexString($sha.ComputeHash($stream)).ToLowerInvariant() } finally { $stream.Dispose(); $sha.Dispose() }
        [pscustomobject]@{ path = $_.FullName.Substring($using:base.Length); size = $_.Length; sha256 = $hash }
    } | Sort-Object path
}

function Compare-SfxtInventory {
    <# Two inventories (Get-SfxtInventory output or its CSV rows) -> one row per path that is not the same:
       status changed / added (only in B) / removed (only in A). -IncludeSame lists the rest too. #>
    param([Parameter(Mandatory)]$A, [Parameter(Mandatory)]$B, [switch]$IncludeSame)
    $left = [System.Collections.Generic.Dictionary[string, object]]::new()
    foreach ($row in $A) { $left[(ConvertTo-SfxtKey $row.path)] = $row }
    $seen = [System.Collections.Generic.HashSet[string]]::new()
    foreach ($row in $B) {
        $key = ConvertTo-SfxtKey $row.path
        [void]$seen.Add($key)
        $old = $null
        if ($left.TryGetValue($key, [ref]$old)) {
            if ($old.sha256 -ne $row.sha256) { [pscustomobject]@{ path = $row.path; status = 'changed'; sizeA = [long]$old.size; sizeB = [long]$row.size; sha256A = $old.sha256; sha256B = $row.sha256 } }
            elseif ($IncludeSame) { [pscustomobject]@{ path = $row.path; status = 'same'; sizeA = [long]$old.size; sizeB = [long]$row.size; sha256A = $old.sha256; sha256B = $row.sha256 } }
        } else { [pscustomobject]@{ path = $row.path; status = 'added'; sizeA = $null; sizeB = [long]$row.size; sha256A = $null; sha256B = $row.sha256 } }
    }
    foreach ($key in $left.Keys) {
        if (-not $seen.Contains($key)) { $old = $left[$key]; [pscustomobject]@{ path = $old.path; status = 'removed'; sizeA = [long]$old.size; sizeB = $null; sha256A = $old.sha256; sha256B = $null } }
    }
}

function Read-EmberManifest {
    param([string]$Path = $script:DefaultManifest)
    $m = Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json -AsHashtable
    $m.Index = @{}
    foreach ($f in $m.files) { $m.Index[(ConvertTo-SfxtKey $f.path)] = $f }
    $m
}

# A manifest state's hash: 'target' is the target's bytes, 'absent' no file, else {size, sha256}.
function Get-StateHash($File, $State) {
    if ($State -eq 'target') { return $File.sha256 }
    if ($State -eq 'absent') { return 'absent' }
    $State.sha256
}

function Get-SfxtVersion {
    <# Which known version a game folder is (a dev/test report; the players' tool is SfxtPatch.exe): its
       SFTK.exe identity (manifest executables) and, per known source, how many manifest files are in that
       source's state; plus how many already are the target. -Quick hashes only when the size cannot tell.
       Read-only. #>
    param([Parameter(Mandatory)][string]$Game, $Manifest = (Read-EmberManifest), [switch]$Quick)
    $exe = Join-Path $Game 'SFTK.exe'
    $exeHash = if (Test-Path -LiteralPath $exe) { Get-SfxtFileHash $exe } else { $null }
    $known = @($Manifest.executables | Where-Object { $_.sha256 -eq $exeHash }) | Select-Object -First 1
    $sources = @($Manifest.sources | ForEach-Object { $_.id } | Where-Object { $_ -ne $Manifest.target })
    $score = [ordered]@{}
    foreach ($s in $sources) { $score[$s] = 0 }
    $linedUp = 0
    $differs = [System.Collections.Generic.List[string]]::new()
    foreach ($f in $Manifest.files) {
        $full = Join-Path $Game $f.path
        $hash = 'absent'
        if (Test-Path -LiteralPath $full -PathType Leaf) {
            $len = (Get-Item -LiteralPath $full).Length
            # Sizes of the states this file could be in: one match (or none) settles it without reading the file.
            $sameSize = [System.Collections.Generic.HashSet[string]]::new()
            if ([long]$f.size -eq $len) { [void]$sameSize.Add($f.sha256) }
            foreach ($s in $sources) { $st = $f.states[$s]; if ($st -is [System.Collections.IDictionary] -and [long]$st.size -eq $len) { [void]$sameSize.Add($st.sha256) } }
            $hash = if ($Quick -and $sameSize.Count -eq 1 -and $f.class -ne 'gameplay' -and -not $f['hashed']) { @($sameSize)[0] } elseif ($Quick -and $sameSize.Count -eq 0) { "size:$len" } else { Get-SfxtFileHash $full }
        }
        if ($hash -eq $f.sha256) { $linedUp++ } else { $differs.Add($f.path) }
        foreach ($s in $sources) { if ((Get-StateHash $f $f.states[$s]) -eq $hash) { $score[$s]++ } }
    }
    $total = @($Manifest.files).Count
    $best = $score.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 1
    $data = if ($linedUp -eq $total) { $Manifest.target } elseif ($best -and $best.Value -eq $total) { $best.Key } elseif ($best) { "unknown (closest $($best.Key): $($best.Value)/$total)" } else { 'unknown' }
    [pscustomobject]@{
        game     = $Game
        exe      = $exeHash
        exeName  = if ($known) { $known.name } else { 'unknown' }
        exeBuild = if ($known) { $known.build } else { $null }   # the sidecar's Build table name
        data     = $data
        scores   = $score
        files    = $total
        linedUp  = $linedUp
        differs  = $differs
    }
}

# The file's class: gameplay (move data, the character/stage tables: hashed into the netplay fingerprint and
# always checked by hash), content (models, textures, UI, sounds: needed to load what can be picked, checked by
# size at launch) or media (movies: optional, never required).
function Get-SfxtFileClass([string]$Path) {
    $k = ConvertTo-SfxtKey $Path
    if ($k -match '\.(bac|bcm)$' -or $k -match '^(patch|resource)\\cmn\\boot\\game\\') { return 'gameplay' }
    # The battle voice cue sheets (<CHR>_CV_E/J, <CHR>_CV2_E/J.acb; not the AWBs): their CueTables time the voice stubs
    # in the sim (Beta 13, net/SoundStubs.hxx), so two machines with other voice files desync (Beta 14, F-b13-2).
    if ($k -match '^resource\\cmn\\battle\\chara\\[^\\]+\\sound\\[^\\]+_cv2?_[ej]\.acb$') { return 'gameplay' }
    if ($k -match '\.wmv$' -or $k -match '\\movie\\') { return 'media' }
    'content'
}

function New-EmberManifest {
    <# The Ember patch manifest from census inventories (Get-SfxtInventory rows per source, the target one
       included). Files: every file of the target's patch/resource/stream trees that some source does not
       already have, plus every gameplay file (so the fingerprint covers them all). Per file: its class, each
       source's state (target / absent / {size, sha256}) and copy recipes (a source file elsewhere with the
       target's bytes, so it can be taken from the player's own install). Overlays: a source given as
       @{ rows = ...; over = 'steam' } is that base with these files on top (Community patch 1.2 on Steam).
       Hashed: sources (earlier releases of the target) whose differing content files are marked "hashed": the
       quick check hashes them and their bytes count in the fingerprint's content=, so that release never passes
       for the target on size alone (Patch.cxx Matches, Fingerprint). #>
    param([Parameter(Mandatory)][hashtable]$Inventories, [Parameter(Mandatory)][string]$Target, [Parameter(Mandatory)][System.Collections.IDictionary]$Header,
        [string[]]$Hashed = @(),
        [string[]]$Trees = @('patch', 'resource', 'stream'),
        [string[]]$Exclude = @('\.bak', '_backup\.', '\.compressed$', '\.log$', 'xop_01_low1\.wmv$', ' - kopia'))
    $maps = @{}
    foreach ($name in $Inventories.Keys) {
        $d = [System.Collections.Generic.Dictionary[string, object]]::new()
        $spec = $Inventories[$name]
        if ($spec -is [hashtable] -and $spec.over) { foreach ($row in $Inventories[$spec.over]) { $d[(ConvertTo-SfxtKey $row.path)] = $row } ; $spec = $spec.rows }
        foreach ($row in $spec) { $d[(ConvertTo-SfxtKey $row.path)] = $row }
        $maps[$name] = $d
    }
    $byHash = @{}   # sha256 -> @{ source = path } of the non-target sources, for copy recipes
    foreach ($name in $maps.Keys) {
        if ($name -eq $Target) { continue }
        foreach ($row in $maps[$name].Values) {
            if (-not $byHash.ContainsKey($row.sha256)) { $byHash[$row.sha256] = [ordered]@{} }
            if (-not $byHash[$row.sha256].Contains($name)) { $byHash[$row.sha256][$name] = $row.path }
        }
    }
    $names = @($maps.Keys | Where-Object { $_ -ne $Target } | Sort-Object)
    $files = foreach ($key in ($maps[$Target].Keys | Sort-Object)) {
        $row = $maps[$Target][$key]
        if ($Trees -notcontains ($key.Split('\')[0])) { continue }
        if ($Exclude | Where-Object { $key -match $_ }) { continue }
        $class = Get-SfxtFileClass $row.path
        $states = [ordered]@{}
        $allHave = $true
        foreach ($name in $names) {
            $other = $null
            if ($maps[$name].TryGetValue($key, [ref]$other)) {
                if ($other.sha256 -eq $row.sha256) { $states[$name] = 'target' }
                else { $states[$name] = [ordered]@{ size = [long]$other.size; sha256 = $other.sha256 }; $allHave = $false }
            } else { $states[$name] = 'absent'; $allHave = $false }
        }
        if ($allHave -and $class -ne 'gameplay') { continue }
        $entry = [ordered]@{ path = $row.path; size = [long]$row.size; sha256 = $row.sha256; class = $class }
        if ($class -eq 'content' -and ($Hashed | Where-Object { $states[$_] -isnot [string] -or $states[$_] -ne 'target' })) { $entry.hashed = $true }
        $entry.states = $states
        if (-not $allHave -and $byHash.ContainsKey($row.sha256)) {
            $copy = @($byHash[$row.sha256].GetEnumerator() | Where-Object { (ConvertTo-SfxtKey $_.Value) -ne $key } | Group-Object { ConvertTo-SfxtKey $_.Value } |
                ForEach-Object { [ordered]@{ source = $_.Group[0].Key; path = $_.Group[0].Value } })
            if ($copy) { $entry.copy = $copy }
        }
        $entry
    }
    $out = [ordered]@{}
    foreach ($k in $Header.Keys) { $out[$k] = $Header[$k] }
    $out.files = @($files)
    $out
}

function Write-EmberManifest {
    <# Writes the manifest as compact JSON, one file entry per line (diffable, small). #>
    param([Parameter(Mandatory)][System.Collections.IDictionary]$Manifest, [Parameter(Mandatory)][string]$Path)
    $lines = [System.Collections.Generic.List[string]]::new()
    $lines.Add('{')
    foreach ($k in $Manifest.Keys) {
        if ($k -eq 'files') { continue }
        $lines.Add('  "' + $k + '": ' + (ConvertTo-Json $Manifest[$k] -Depth 10 -Compress) + ',')
    }
    $lines.Add('  "files": [')
    $n = @($Manifest.files).Count
    for ($i = 0; $i -lt $n; $i++) { $lines.Add('    ' + (ConvertTo-Json $Manifest.files[$i] -Depth 10 -Compress) + $(if ($i -lt $n - 1) { ',' } else { '' })) }
    $lines.Add('  ]')
    $lines.Add('}')
    [System.IO.File]::WriteAllLines([IO.Path]::GetFullPath($Path), $lines)
}

Export-ModuleMember -Function Get-SfxtInventory, Compare-SfxtInventory, Read-EmberManifest, Get-SfxtVersion, Get-SfxtFileClass, New-EmberManifest, Write-EmberManifest, Get-SfxtFileHash, ConvertTo-SfxtKey
