# A binary's debug identity and its PDB's, read from the files (package CR): a minidump names each module by the PE's
# CodeView record (the PDB's GUID and age), and Bugsink finds the symbols by that debug id, so a PDB from another link
# of the same name is no use. Every binary we ship is paired with its PDB and the pair checked before it is packed
# (scripts\package.ps1) and again before it is uploaded (scripts\upload-symbols.ps1).
#   Get-PeDebugInfo <exe|dll>    Guid, Age, PdbName (the CodeView path's file name), DebugId, CodeId, Machine
#   Get-PdbDebugInfo <pdb>       Guid, Age (the DBI stream's, which the PE's CodeView age matches), InfoAge, DebugId
#   Assert-PdbMatch <bin> <pdb>  both, or a throw that says what differs
#   Find-Pdb <bin> <folder...>   the PDB the binary names, from the folders given (its own first)
# DebugId is Sentry's form, <guid>-<age in hex>; CodeId is the PE's TimeDateStamp (8 hex) and SizeOfImage (hex).
Set-StrictMode -Version 3

function Read-U16([byte[]]$b, [int]$at) { [BitConverter]::ToUInt16($b, $at) }
function Read-U32([byte[]]$b, [int]$at) { [BitConverter]::ToUInt32($b, $at) }

function Get-PeDebugInfo([Parameter(Mandatory)][string]$Path) {
    $b = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Path).Path)
    if ($b.Length -lt 0x40 -or $b[0] -ne 0x4D -or $b[1] -ne 0x5A) { throw "${Path}: not a PE file (no MZ)" }
    $pe = [int](Read-U32 $b 0x3C)
    if ($pe + 24 -gt $b.Length -or (Read-U32 $b $pe) -ne 0x00004550) { throw "${Path}: not a PE file (no PE signature)" }
    $machine = Read-U16 $b ($pe + 4)
    $sections = Read-U16 $b ($pe + 6)
    $stamp = Read-U32 $b ($pe + 8)
    $optSize = Read-U16 $b ($pe + 20)
    $opt = $pe + 24
    $magic = Read-U16 $b $opt
    $dirs = switch ($magic) { 0x10b { $opt + 96 } 0x20b { $opt + 112 } default { throw "${Path}: unknown optional header 0x$('{0:x}' -f $magic)" } }
    $sizeOfImage = Read-U32 $b ($opt + 56)
    $debugRva = Read-U32 $b ($dirs + 6 * 8)
    $debugSize = Read-U32 $b ($dirs + 6 * 8 + 4)
    $table = $opt + $optSize
    $toFile = {
        param([uint32]$rva)
        for ($i = 0; $i -lt $sections; $i++) {
            $s = $table + 40 * $i
            $va = Read-U32 $b ($s + 12); $raw = Read-U32 $b ($s + 16); $ptr = Read-U32 $b ($s + 20); $vs = Read-U32 $b ($s + 8)
            if ($rva -ge $va -and $rva -lt $va + [Math]::Max($vs, $raw)) { return [int]($rva - $va + $ptr) }
        }
        -1
    }
    if (-not $debugRva) { throw "${Path}: no debug directory (linked without /DEBUG)" }
    $at = & $toFile $debugRva
    for ($e = 0; $at -ge 0 -and $e -lt [int]($debugSize / 28); $e++) {
        $entry = $at + 28 * $e
        if ((Read-U32 $b ($entry + 12)) -ne 2) { continue } # IMAGE_DEBUG_TYPE_CODEVIEW
        $cv = [int](Read-U32 $b ($entry + 24))
        $cvSize = [int](Read-U32 $b ($entry + 16))
        if ((Read-U32 $b $cv) -ne 0x53445352) { continue } # "RSDS"
        $guid = [Guid]::new([byte[]]$b[($cv + 4)..($cv + 19)])
        $age = Read-U32 $b ($cv + 20)
        $end = [Array]::IndexOf($b, [byte]0, $cv + 24)
        if ($end -lt 0 -or $end -gt $cv + $cvSize) { $end = $cv + $cvSize }
        $pdbPath = [Text.Encoding]::UTF8.GetString($b, $cv + 24, $end - $cv - 24)
        return [pscustomobject]@{
            Path    = $Path
            Guid    = $guid
            Age     = $age
            PdbName = [IO.Path]::GetFileName($pdbPath.Replace('/', '\'))
            DebugId = "$guid-$('{0:x}' -f $age)"
            CodeId  = '{0:X8}{1:x}' -f $stamp, $sizeOfImage
            Machine = switch ($machine) { 0x14c { 'x86' } 0x8664 { 'x86_64' } 0xaa64 { 'arm64' } default { '0x{0:x}' -f $machine } }
        }
    }
    throw "${Path}: no CodeView (RSDS) record: its PDB cannot be matched"
}

# The first `count` bytes (at most one block) of MSF stream `index` of a PDB (MSF 7.00), or $null.
function Read-MsfStream([byte[]]$b, [int]$index, [int]$count) {
    $block = [int](Read-U32 $b 32)
    $dirBytes = [int](Read-U32 $b 44)
    $mapAt = [int](Read-U32 $b 52) * $block
    $dirBlocks = [Math]::Ceiling($dirBytes / $block)
    $dir = [byte[]]::new($dirBlocks * $block)
    for ($i = 0; $i -lt $dirBlocks; $i++) { [Array]::Copy($b, [int](Read-U32 $b ($mapAt + 4 * $i)) * $block, $dir, $i * $block, $block) }
    $streams = [int](Read-U32 $dir 0)
    if ($index -ge $streams) { return $null }
    $at = 4 + 4 * $streams
    for ($s = 0; $s -lt $index; $s++) {
        $size = Read-U32 $dir (4 + 4 * $s)
        if ($size -ne [uint32]::MaxValue) { $at += 4 * [Math]::Ceiling($size / $block) }
    }
    $size = Read-U32 $dir (4 + 4 * $index)
    if ($size -eq [uint32]::MaxValue -or $size -eq 0) { return $null }
    $n = [int][Math]::Min([Math]::Min([int64]$size, [int64]$count), [int64]$block)
    $out = [byte[]]::new($n)
    [Array]::Copy($b, [int](Read-U32 $dir $at) * $block, $out, 0, $n)
    , $out
}

function Get-PdbDebugInfo([Parameter(Mandatory)][string]$Path) {
    $b = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Path).Path)
    $magic = 'Microsoft C/C++ MSF 7.00'
    if ($b.Length -lt 56 -or [Text.Encoding]::ASCII.GetString($b, 0, $magic.Length) -ne $magic) { throw "${Path}: not an MSF 7.00 PDB" }
    $info = Read-MsfStream $b 1 28
    if (-not $info -or $info.Length -lt 28) { throw "${Path}: no PDB info stream" }
    $guid = [Guid]::new([byte[]]$info[12..27])
    $infoAge = Read-U32 $info 8
    $dbi = Read-MsfStream $b 3 12
    $age = if ($dbi -and $dbi.Length -ge 12) { Read-U32 $dbi 8 } else { $infoAge }
    [pscustomobject]@{ Path = $Path; Guid = $guid; Age = $age; InfoAge = $infoAge; DebugId = "$guid-$('{0:x}' -f $age)" }
}

function Assert-PdbMatch([Parameter(Mandatory)][string]$Binary, [Parameter(Mandatory)][string]$Pdb) {
    $pe = Get-PeDebugInfo $Binary
    $p = Get-PdbDebugInfo $Pdb
    if ($pe.Guid -ne $p.Guid) { throw "$(Split-Path $Pdb -Leaf) is not $(Split-Path $Binary -Leaf)'s: GUID $($p.Guid), the binary names $($pe.Guid)" }
    if ($pe.Age -ne $p.Age -and $pe.Age -ne $p.InfoAge) { throw "$(Split-Path $Pdb -Leaf) is not $(Split-Path $Binary -Leaf)'s: age $($p.Age), the binary names $($pe.Age)" }
    [pscustomobject]@{ Binary = $Binary; Pdb = $Pdb; DebugId = $pe.DebugId; CodeId = $pe.CodeId; PdbName = $pe.PdbName; Machine = $pe.Machine }
}

function Find-Pdb([Parameter(Mandatory)][string]$Binary, [string[]]$Folder = @()) {
    $name = (Get-PeDebugInfo $Binary).PdbName
    foreach ($dir in @(Split-Path $Binary -Parent) + $Folder) {
        if ($dir -and (Test-Path -LiteralPath (Join-Path $dir $name))) { return (Join-Path $dir $name) }
    }
    $null
}

Export-ModuleMember -Function Get-PeDebugInfo, Get-PdbDebugInfo, Assert-PdbMatch, Find-Pdb
