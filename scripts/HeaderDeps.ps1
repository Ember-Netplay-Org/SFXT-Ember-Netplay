# Ninja's header deps checked against the folders a build is made from (scripts/build.ps1 dot-sources this).
#
# A compiler cache hit (sccache, ccache) hands back the /showIncludes of the compile that filled the cache. When that
# compile was another checkout's or another build tree's (a cache seeded from another tree, base dirs that make two
# trees' compiles one key), ninja records those headers as the object's deps, and a later header change in this build's
# own checkouts or tree does not rebuild the object: the build links it, compiled from the old header, beside objects
# compiled from the new one, two layouts of one type in one binary. Repair-HeaderDeps compiles such objects again past
# the cache before the build, so ninja decides from their real headers.

# The objects in `ninja -t deps` output that record a header under none of $Roots (folders; / or \ separators). Ninja
# on Windows records a header on the build tree's drive relative to it, $BuildDir.
function Select-ForeignDepObject([string[]]$DepsText, [string]$BuildDir, [string[]]$Roots) {
    $comparison = if ($IsWindows) { [StringComparison]::OrdinalIgnoreCase } else { [StringComparison]::Ordinal }
    $prefixes = @($Roots | ForEach-Object { $_.Replace('\', '/').TrimEnd('/') + '/' })
    $object = $null
    $foreign = [Collections.Generic.List[string]]::new()
    foreach ($line in $DepsText) {
        if ($line -match '^(\S.*): #deps \d+') { $object = $Matches[1]; continue }
        $dep = $line.Trim()
        if (!$dep -or !$object -or ($foreign.Count -and $foreign[-1] -eq $object)) { continue }
        $dep = [IO.Path]::GetFullPath($dep, $BuildDir).Replace('\', '/')
        $own = $false
        foreach ($prefix in $prefixes) { if ($dep.StartsWith($prefix, $comparison)) { $own = $true; break } }
        if (!$own) { $foreign.Add($object) }
    }
    $foreign
}

# Compiles every object of $BuildDir whose recorded deps leave $Roots again, past the compiler cache (which the fresh
# compile overwrites), then checks that none is left: a header that is still outside is one the build really includes
# from a folder its receipt does not name. An object the tree no longer has is left to the build, which compiles it.
function Repair-HeaderDeps([string]$Ninja, [string]$BuildDir, [string[]]$Roots) {
    if (!(Test-Path -LiteralPath (Join-Path $BuildDir '.ninja_deps'))) { return }
    $objects = @(Select-ForeignDepObject (& $Ninja -C $BuildDir -t deps) $BuildDir $Roots |
        Where-Object { Test-Path -LiteralPath (Join-Path $BuildDir $_) })
    if (!$objects) { return }
    Write-Host "== $($objects.Count) objects record headers of another checkout or build tree: compiling them again, uncached"
    foreach ($object in $objects) { Remove-Item -LiteralPath (Join-Path $BuildDir $object) }
    $env:SCCACHE_RECACHE = '1'
    $env:CCACHE_RECACHE = '1'
    try {
        & $Ninja -C $BuildDir @objects
        if ($LASTEXITCODE) { throw "compiling the objects with foreign headers again failed ($LASTEXITCODE)" }
    } finally {
        Remove-Item env:SCCACHE_RECACHE, env:CCACHE_RECACHE
    }
    $left = @(Select-ForeignDepObject (& $Ninja -C $BuildDir -t deps) $BuildDir $Roots | Where-Object { $objects -contains $_ })
    if ($left) { throw "$($left[0]) (and $($left.Count - 1) more) include headers from outside $($Roots -join ', ')" }
}
