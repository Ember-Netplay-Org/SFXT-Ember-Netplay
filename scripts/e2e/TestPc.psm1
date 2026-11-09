using module .\Flow.psm1
using module .\E2e.psm1
# Two-machine scenarios (matrix.json "machines"): instances on DEV run as in E2e.psm1; an instance on the test PC
# (skill sfxt-testpc, fraccie@192.168.0.189) runs there, in its console session, through the same recipe:
#   - DEV holds D:\sfxt-re\tmp\testpc.lock (and desktop.lock for the DEV game) for the whole run;
#   - its package goes by scp through WSL to the fixed <binRoot>\e2e\bin\i<n> (the one path its firewall rule allows:
#     Set-E2eRemoteBridgeRule), its data to <binRoot>\e2e\<run>\i<n>\data;
#   - a scheduled task with an Interactive principal starts the launcher there (ssh has no desktop), and before it a
#     second one starts ShotAgent.ps1 under a headless conhost, which takes each `shot` in that session when asked;
#   - one ssh call a second mirrors its logs into the local i<n>\data, so the flows and the verdict read local files
#     (a failed call keeps the last state; only several in a row fail the run);
#   - at the end the bridge is asked to leave (Stop-E2eBridge.ps1, so its STATS reach bridge.log), the game is closed,
#     the logs come back whole, the task is removed and the remote run folder deleted.
# Remote commands are PowerShell 7 scripts piped over ssh's stdin (no quoting through three shells).
Set-StrictMode -Version 3.0

# ssh and scp share one master connection per machine (ControlMaster), so a call skips the ssh handshake; the wsl.exe
# start and the remote pwsh start remain, about half a second a call. The socket lives on WSL's own file system
# (~ is the WSL home: a socket cannot live on /mnt/c), and Complete-E2eRemote closes the master (ssh -O exit).
$script:SshOptions = @('-o', 'BatchMode=yes', '-o', 'ConnectTimeout=10',
    '-o', 'ControlMaster=auto', '-o', 'ControlPath=~/.ssh/cm-%C', '-o', 'ControlPersist=10m')
$script:Ssh = @('-e', 'ssh') + $script:SshOptions
$script:Scp = @('-e', 'scp') + $script:SshOptions
$script:RemoteShell = 'pwsh -NoProfile -NonInteractive -Command "& ([scriptblock]::Create([Console]::In.ReadToEnd()))"'
# The mirror: one ssh round trip at most this often, whatever the flow loop asks.
$script:SyncMs = 1000
# A failed mirror round trip keeps the last state it had; the run fails only after this many failures in a row, or
# this long without one that worked (a dropped packet or a slow ssh start is not a failed run).
$script:SyncFailuresMax = 5
$script:SyncStaleMs = 15000
# The data folder's logs the flows read (E2eLiveIo.LogPath), by file name.
$script:LogFiles = 'sfxt.log', 'xlive.log', 'sfxt-launcher.log', 'bridge.log'
# The scheduled task's launcher must appear within this long, as Start-E2eViaTask allows on DEV.
$script:TaskStartSeconds = 15

# --- plan side (pure) --------------------------------------------------------------------------------------------

# C:\a\b -> /mnt/c/a/b, the path WSL's scp reads this PC's files by.
function ConvertTo-E2eWslPath([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    if ($full -notmatch '^([A-Za-z]):\\(.*)$') { throw "not a drive path: $Path" }
    '/mnt/' + $Matches[1].ToLowerInvariant() + '/' + ($Matches[2] -replace '\\', '/')
}

# A literal for a remote script: single-quoted, quotes doubled.
function ConvertTo-E2eLiteral([string]$Text) { "'" + $Text.Replace("'", "''") + "'" }

# --- the test PC -------------------------------------------------------------------------------------------------

function Invoke-E2eRemote {
    <# Runs a PowerShell 7 script on the machine; returns its output lines, throws when ssh or the script fails. #>
    param([Parameter(Mandatory)][string]$Ssh, [Parameter(Mandatory)][string]$Script)
    $out = $Script | & wsl @script:Ssh $Ssh $script:RemoteShell 2>&1
    if ($LASTEXITCODE) { throw "ssh $Ssh failed (exit $LASTEXITCODE): $($out -join "`n")" }
    @($out | ForEach-Object { "$_" })
}

function Copy-E2eToRemote {
    <# Copies a local folder's contents into a remote folder (created), by scp through WSL. #>
    param([Parameter(Mandatory)][string]$Ssh, [Parameter(Mandatory)][string]$Local, [Parameter(Mandatory)][string]$Remote)
    [void](Invoke-E2eRemote $Ssh "New-Item -ItemType Directory -Force $(ConvertTo-E2eLiteral $Remote) | Out-Null")
    $files = @(Get-ChildItem -LiteralPath $Local -Force | ForEach-Object { ConvertTo-E2eWslPath $_.FullName })
    if (-not $files) { return }
    # One retry: WSL's network now and then times out a connection (WSAETIMEDOUT, run 20261109-1414-testpc4 r5).
    for ($try = 1; $try -le 2; $try++) {
        $out = & wsl @script:Scp -r @files "${Ssh}:$($Remote -replace '\\', '/')/" 2>&1
        if (-not $LASTEXITCODE) { return }
    }
    throw "scp to $Ssh`:$Remote failed: $(($out -join "`n") -replace "`0", '')"
}

function Copy-E2eFromRemote {
    <# Copies a remote folder's contents into a local folder (created). A missing remote folder copies nothing. #>
    param([Parameter(Mandatory)][string]$Ssh, [Parameter(Mandatory)][string]$Remote, [Parameter(Mandatory)][string]$Local)
    New-Item -ItemType Directory -Force $Local | Out-Null
    $names = Invoke-E2eRemote $Ssh "if (Test-Path -LiteralPath $(ConvertTo-E2eLiteral $Remote)) { Get-ChildItem -LiteralPath $(ConvertTo-E2eLiteral $Remote) -Force | ForEach-Object Name }"
    if (-not $names) { return }
    $sources = @($names | ForEach-Object { "${Ssh}:$($Remote -replace '\\', '/')/$_" })
    # -p keeps the remote times: a shot's file time is when it was taken, not when the run ended.
    $out = & wsl @script:Scp -r -p @sources "$(ConvertTo-E2eWslPath $Local)/" 2>&1
    if ($LASTEXITCODE) { throw "scp from $Ssh`:$Remote failed: $($out -join "`n")" }
}

function Copy-E2eFolderToRemote {
    <# A local folder's contents into a remote folder as one tar file (the save seed: 602 files); Copy-E2eToRemote when tar fails. #>
    param([Parameter(Mandatory)][string]$Ssh, [Parameter(Mandatory)][string]$Local, [Parameter(Mandatory)][string]$Remote)
    $tarName = 'e2e-seed-' + [guid]::NewGuid().ToString('N').Substring(0, 8) + '.tar'
    $localTar = Join-Path ([IO.Path]::GetTempPath()) $tarName
    try {
        & tar.exe -cf $localTar -C $Local . 2>&1 | Out-Null
        if (-not $LASTEXITCODE) {
            [void](Invoke-E2eRemote $Ssh "New-Item -ItemType Directory -Force $(ConvertTo-E2eLiteral $Remote) | Out-Null")
            $remoteTar = Join-Path (Split-Path $Remote) $tarName
            $o = & wsl @script:Scp $(ConvertTo-E2eWslPath $localTar) "${Ssh}:$($remoteTar -replace '\\', '/')" 2>&1
            if (-not $LASTEXITCODE) {
                $out = Invoke-E2eRemote $Ssh @"
& tar.exe -xf $(ConvertTo-E2eLiteral $remoteTar) -C $(ConvertTo-E2eLiteral $Remote) 2>&1 | Out-Null
`$code = `$LASTEXITCODE
Remove-Item -LiteralPath $(ConvertTo-E2eLiteral $remoteTar) -Force -ErrorAction SilentlyContinue
if (`$code) { 'untar failed' } else { 'untar ok' }
"@
                if ($out -contains 'untar ok') { return }
            }
        }
    } finally {
        Remove-Item -LiteralPath $localTar -Force -ErrorAction SilentlyContinue
    }
    Copy-E2eToRemote -Ssh $Ssh -Local $Local -Remote $Remote
}

function Copy-E2eFolderFromRemote {
    <#
    A remote folder's contents into a local folder as one tar file (Windows' tar.exe on both ends): an instance's data
    holds its Documents, the save's 600 slot files among them, which scp -r copies one at a time (minutes for four
    games). Falls back to Copy-E2eFromRemote when tar fails.
    #>
    param([Parameter(Mandatory)][string]$Ssh, [Parameter(Mandatory)][string]$Remote, [Parameter(Mandatory)][string]$Local)
    New-Item -ItemType Directory -Force $Local | Out-Null
    $tarName = 'e2e-data-' + [guid]::NewGuid().ToString('N').Substring(0, 8) + '.tar'
    $remoteTar = Join-Path (Split-Path $Remote) $tarName
    $out = Invoke-E2eRemote $Ssh @"
`$dir = $(ConvertTo-E2eLiteral $Remote)
if (-not (Test-Path -LiteralPath `$dir)) { 'none'; return }
& tar.exe -cf $(ConvertTo-E2eLiteral $remoteTar) -C `$dir . 2>&1 | Out-Null
if (`$LASTEXITCODE) { 'tar failed' } else { 'tar ok' }
"@
    if ($out -contains 'none') { return }
    $localTar = Join-Path $Local $tarName
    $ok = $false
    if ($out -contains 'tar ok') {
        $o = & wsl @script:Scp -p "${Ssh}:$($remoteTar -replace '\\', '/')" "$(ConvertTo-E2eWslPath $Local)/" 2>&1
        if (-not $LASTEXITCODE) { & tar.exe -xf $localTar -C $Local 2>&1 | Out-Null; $ok = -not $LASTEXITCODE }
        Remove-Item -LiteralPath $localTar -Force -ErrorAction SilentlyContinue
        [void](Invoke-E2eRemote $Ssh "Remove-Item -LiteralPath $(ConvertTo-E2eLiteral $remoteTar) -Force -ErrorAction SilentlyContinue")
    }
    if (-not $ok) { Copy-E2eFromRemote -Ssh $Ssh -Remote $Remote -Local $Local }
}

function Enter-E2eLock {
    <#
    Takes a lock file (the test PC's and DEV's desktop are shared with people and other agents): created only if it
    does not exist, retried every RetrySeconds up to MaxMinutes. Returns once held; throws when it never came free.
    #>
    param([Parameter(Mandatory)][string]$Path, [string]$Owner = "e2e $PID", [int]$RetrySeconds = 30, [int]$MaxMinutes = 120)
    $deadline = [DateTime]::UtcNow.AddMinutes($MaxMinutes)
    while ($true) {
        try {
            $f = New-Item -ItemType File -Path $Path -ErrorAction Stop
            Set-Content -LiteralPath $f.FullName -Value "$Owner $((Get-Date).ToString('o'))"
            return
        } catch [System.IO.IOException] {
            if ([DateTime]::UtcNow -ge $deadline) { throw "$Path is still held after $MaxMinutes min: $(Get-Content -LiteralPath $Path -Raw -ErrorAction SilentlyContinue)" }
            Write-Host "waiting for $Path ($(Get-Content -LiteralPath $Path -Raw -ErrorAction SilentlyContinue))"
            Start-Sleep -Seconds $RetrySeconds
        }
    }
}

function Exit-E2eLock([string]$Path) { Remove-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue }

function Get-E2eBridgeRuleScript {
    <#
    The remote script that keeps the one inbound rule a remote bridge needs: UDP allowed for <bin>\sfxt-bridge.exe on
    the Private profile (the LAN), by a fixed rule name, added when it is missing (the ssh session is elevated). Its
    output: 'rule added' or 'rule present', and 'block <names>' for an enabled inbound block rule on the same program
    (Windows writes those when someone answers its "blocked some features" prompt with Cancel; a block wins over an
    allow, so the run reports it rather than deleting someone's choice).
    #>
    param([Parameter(Mandatory)][string]$Bin, [Parameter(Mandatory)][int]$Index)
    $program = Join-Path $Bin 'sfxt-bridge.exe'
    @"
`$program = $(ConvertTo-E2eLiteral $program)
`$id = 'SfxtEmberBridgeE2e-i$Index'
if (Get-NetFirewallRule -Name `$id -ErrorAction SilentlyContinue) { 'rule present' } else {
    New-NetFirewallRule -Name `$id -DisplayName 'SFxT Ember bridge (e2e i$Index)' -Direction Inbound -Action Allow ``
        -Protocol UDP -Program `$program -Profile Private ``
        -Description 'Lets the e2e harness bridge take direct LAN paths (scripts/e2e/TestPc.psm1).' | Out-Null
    'rule added'
}
`$blocks = @(Get-NetFirewallApplicationFilter -Program `$program -ErrorAction SilentlyContinue | Get-NetFirewallRule |
    Where-Object { `$_.Direction -eq 'Inbound' -and `$_.Action -eq 'Block' -and `$_.Enabled -eq 'True' })
if (`$blocks) { 'block ' + ((`$blocks | ForEach-Object DisplayName) -join '; ') }
"@
}

function Set-E2eRemoteBridgeRule {
    <# Keeps the remote bridge's firewall rule (Get-E2eBridgeRuleScript); throws when a block rule overrides it. #>
    param([Parameter(Mandatory)][string]$Ssh, [Parameter(Mandatory)][string]$Bin, [Parameter(Mandatory)][int]$Index)
    $out = Invoke-E2eRemote $Ssh (Get-E2eBridgeRuleScript -Bin $Bin -Index $Index)
    $block = $out | Where-Object { $_ -like 'block *' }
    if ($block) { throw "$Ssh`: an inbound block rule names $Bin\sfxt-bridge.exe ($($block.Substring(6))): the bridge would stay on the relay" }
    if ($out -contains 'rule added') { Write-Host "$Ssh`: added the inbound UDP rule for $Bin\sfxt-bridge.exe (Private profile)" }
}

function Get-E2eGameCopyScript {
    <#
    The remote script that makes (or checks) one instance's game copy (matrix.json machines.<m>.instances): a folder
    with a junction to each of the source's links (archive, patch, resource, stream, XLiveLessNess\dlc) and a copy of
    each of its small root files. The source is only read. An existing copy is kept: a missing link or file is added,
    a link that points elsewhere or a file whose size differs is a problem (printed 'problem <what>'), not replaced.
    Prints 'copy made <dir>' or 'copy kept <dir>'.
    #>
    param([Parameter(Mandatory)][string]$Source, [Parameter(Mandatory)][string]$GameDir, [Parameter(Mandatory)][string[]]$Links, [Parameter(Mandatory)][string[]]$Files)
    $linkList = ($Links | ForEach-Object { ConvertTo-E2eLiteral $_ }) -join ', '
    $fileList = ($Files | ForEach-Object { ConvertTo-E2eLiteral $_ }) -join ', '
    @"
`$source = $(ConvertTo-E2eLiteral $Source)
`$dir = $(ConvertTo-E2eLiteral $GameDir)
if (-not (Test-Path -LiteralPath (Join-Path `$source 'SFTK.exe'))) { "problem the source `$source has no SFTK.exe"; return }
`$made = `$false
New-Item -ItemType Directory -Force `$dir | Out-Null
foreach (`$link in @($linkList)) {
    `$path = Join-Path `$dir `$link
    `$target = Join-Path `$source `$link
    `$item = Get-Item -LiteralPath `$path -Force -ErrorAction SilentlyContinue
    if (-not `$item) {
        New-Item -ItemType Directory -Force (Split-Path `$path) | Out-Null
        New-Item -ItemType Junction -Path `$path -Target `$target | Out-Null
        `$made = `$true
    } elseif (`$item.LinkType -ne 'Junction' -or @(`$item.Target)[0].TrimEnd('\') -ne `$target.TrimEnd('\')) { "problem `$path is not a junction to `$target" }
}
foreach (`$file in @($fileList)) {
    `$path = Join-Path `$dir `$file
    `$from = Join-Path `$source `$file
    if (-not (Test-Path -LiteralPath `$from)) { "problem the source has no `$file"; continue }
    if (-not (Test-Path -LiteralPath `$path)) { Copy-Item -LiteralPath `$from `$path; `$made = `$true }
    elseif ((Get-Item -LiteralPath `$path).Length -ne (Get-Item -LiteralPath `$from).Length) { "problem `$path differs from the source's" }
}
if (`$made) { "copy made `$dir" } else { "copy kept `$dir" }
"@
}

function Test-E2eRemotePreflight {
    <#
    The test PC is reachable, runs the build matrix.json names, has no game of anyone else's running, and lets its
    bridge's UDP in on the LAN (Set-E2eRemoteBridgeRule; a hub run has no bridge). With several games there, each one's
    game copy is made first (Get-E2eGameCopyScript); each instance's ports (I4) and the hub's link port must be free.
    #>
    param([Parameter(Mandatory)][hashtable]$Matrix, [Parameter(Mandatory)][System.Collections.IDictionary]$Plan)
    $first = $true
    foreach ($inst in @($Plan.instances | Where-Object { $_['remote'] })) {
        $r = $inst.remote
        if ($Plan.transport -ne 'hub') { Set-E2eRemoteBridgeRule -Ssh $r.ssh -Bin $r.bin -Index $inst.index }
        $problems = @()
        if ($r['gameSource']) {
            $ic = $Matrix.machines[$r.machine].instances
            $copy = Invoke-E2eRemote $r.ssh (Get-E2eGameCopyScript -Source $r.gameSource -GameDir $r.gameDir -Links @($ic.links) -Files @($ic.files))
            $problems += @($copy | Where-Object { $_ -like 'problem *' } | ForEach-Object { "$($r.machine): $($_.Substring(8))" })
            $copy | Where-Object { $_ -like 'copy made *' } | ForEach-Object { Write-Host "$($r.machine): instance $($inst.index): $_ (from $($r.gameSource))" }
        }
        $exe = Join-Path $r.gameDir 'SFTK.exe'
        $ports = @($inst.portBase..($inst.portBase + 15))
        if ($first -and $Plan.hub -and $Plan.hub['remote']) { $ports += $Plan.hub.link }
        $out = Invoke-E2eRemote $r.ssh @"
`$exe = $(ConvertTo-E2eLiteral $exe)
if (-not (Test-Path -LiteralPath `$exe)) { "missing `$exe" } else { "sha " + (Get-FileHash -LiteralPath `$exe).Hash.ToLowerInvariant() }
`$running = @(Get-Process SFTK -ErrorAction SilentlyContinue)
if (`$running) { "running " + (`$running.Id -join ',') }
`$ports = @($($ports -join ', '))
`$busy = @(Get-NetTCPConnection -State Listen -ErrorAction SilentlyContinue | Where-Object { `$_.LocalPort -in `$ports } | ForEach-Object LocalPort) +
    @(Get-NetUDPEndpoint -ErrorAction SilentlyContinue | Where-Object { `$_.LocalPort -in `$ports } | ForEach-Object LocalPort)
if (`$busy) { "busy " + ((`$busy | Sort-Object -Unique) -join ',') }
"steam " + [bool](Get-Process steam -ErrorAction SilentlyContinue)
"@
        $sha = $out | Where-Object { $_ -like 'sha *' } | ForEach-Object { $_.Substring(4) }
        if ($out -like 'missing *') { $problems += "$($r.machine): $exe not found" }
        elseif ($sha -ne $Matrix.game.sha256) { $problems += "$($r.machine): $exe is sha256 $sha, not $($Matrix.game.build) ($($Matrix.game.sha256))" }
        $running = $out | Where-Object { $_ -like 'running *' }
        if ($running) { $problems += "$($r.machine): SFTK is already running ($running)" }
        $busy = $out | Where-Object { $_ -like 'busy *' }
        if ($busy) { $problems += "$($r.machine): ports in use: $($busy.Substring(5))" }
        # U20: the Community build needs no Steam (no steam_api import); each run still says whether it ran there.
        $steam = $out | Where-Object { $_ -like 'steam *' } | Select-Object -First 1
        if ($first -and $steam) { Write-Host "$($r.machine): steam running: $($steam.Substring(6))" }
        $first = $false
        if ($problems) { throw "preflight failed:`n  " + ($problems -join "`n  ") }
    }
}

function Publish-E2eRemote {
    <#
    Copies each remote instance's package (i<n>\bin, with its sfxt.env), the shot agent with its window module and the
    bridge stop helper (Stop-E2eBridge.ps1), and
    the save seed (Resolve-E2eSaveSeed) as its Documents folder (<data>\documents).
    #>
    param([Parameter(Mandatory)][System.Collections.IDictionary]$Plan, [Parameter(Mandatory)][string]$Run, [string]$SaveSeed)
    foreach ($inst in @($Plan.instances | Where-Object { $_['remote'] })) {
        $r = $inst.remote
        # The bin folder is fixed across runs (the firewall rule names it): emptied first, so no file of an older
        # package stays beside this one. A bridge left running from it (an earlier run that died) is stopped first;
        # testpc.lock keeps every other run off this folder, so only this harness's own processes match. A file
        # that still cannot be removed throws here, not later in scp.
        $bin = ConvertTo-E2eLiteral $r.bin
        $binGlob = ConvertTo-E2eLiteral ([WildcardPattern]::Escape($r.bin.TrimEnd('\')) + '\*')
        [void](Invoke-E2eRemote $r.ssh (
            "Get-Process sfxt-bridge -ErrorAction SilentlyContinue | Where-Object Path -like $binGlob | Stop-Process -Force; " +
            "if (Test-Path -LiteralPath $bin) { Get-ChildItem -LiteralPath $bin -Force | Remove-Item -Recurse -Force -ErrorAction Stop }"))
        Copy-E2eToRemote $r.ssh (Join-Path $Run "i$($inst.index)\bin") $r.bin
        $tools = Join-Path $Run "i$($inst.index)\tools"
        New-Item -ItemType Directory -Force $tools | Out-Null
        Copy-Item (Join-Path $PSScriptRoot 'GameWindow.psm1'), (Join-Path $PSScriptRoot 'ShotAgent.ps1'), (Join-Path $PSScriptRoot 'Stop-E2eBridge.ps1'), (Join-Path $PSScriptRoot 'HubRun.ps1') $tools
        Copy-E2eToRemote $r.ssh $tools $r.tools
        [void](Invoke-E2eRemote $r.ssh "New-Item -ItemType Directory -Force $(ConvertTo-E2eLiteral $r.data) | Out-Null")
        if ($SaveSeed) { Copy-E2eFolderToRemote $r.ssh $SaveSeed (Join-Path $r.data 'documents') }
        if ($Plan['windowedConfig']) {
            # The same layout as on DEV (Copy-E2eWindowedConfig), staged here and sent as a folder.
            $stage = Join-Path $Run "i$($inst.index)\windowed"
            Copy-E2eWindowedConfig -Config $Plan.windowedConfig -Data $stage
            Copy-E2eToRemote $r.ssh (Join-Path $stage 'documents') (Join-Path $r.data 'documents')
        }
    }
}

# --- the live IO -------------------------------------------------------------------------------------------------

# What DEV knows of one instance on another machine.
class E2eRemoteInstance {
    [int]$Index
    [System.Collections.IDictionary]$Remote   # the plan's remote block: machine, ssh, user, run, bin, data, tools, gameDir
    [hashtable]$Offsets = @{}   # log file -> bytes mirrored so far
    [bool]$Launched
    [int]$LauncherPid
    [int]$GamePid
    [bool]$Alive
    [bool]$PressPending
    [long]$LastSyncMs = -1
    [long]$LastSyncOkMs = -1     # the last round trip that worked (or the launch)
    [int]$SyncFailures           # failed round trips in a row
    [bool]$Killed
    [bool]$ShotAgent             # the launch saw 'shot agent up', and no request has gone unanswered since
    [bool]$Tiled                 # its window is at its plan tile (remote.tile; ShotAgent.ps1 moved it)
}

class E2eTwoPcIo : E2eLiveIo {
    [hashtable]$Remote = @{}    # instance index -> E2eRemoteInstance
    [bool]$HubUp                # StartHub started the run's hub on the games' machine (plan.hub.remote)

    E2eTwoPcIo([string]$run, [System.Collections.IDictionary]$plan, [string]$gameDir, [string]$startMode) : base($run, $plan, $gameDir, $startMode) {
        foreach ($p in $plan.instances) {
            if ($p['remote']) { $this.Remote[[int]$p.index] = [E2eRemoteInstance]@{ Index = $p.index; Remote = $p.remote } }
        }
    }

    [string] RunRemote([E2eRemoteInstance]$r, [string]$script) { return (Invoke-E2eRemote $r.Remote.ssh $script) -join "`n" }

    # One round trip: what each log gained, whether press.txt is still there, and whether the game is up. A failed one
    # keeps the last state; it throws only after SyncFailuresMax in a row or SyncStaleMs without one that worked.
    # The other launched games on the same machine whose mirror is half a period old or more come along in the same
    # round trip (testpc-4: one call a second for four games, not four), each reply line tagged 'I<n> '.
    [void] Sync([E2eRemoteInstance]$r, [bool]$force) {
        if (-not $r.Launched) { return }
        $now = $this.NowMs()
        if (-not $force -and $r.LastSyncMs -ge 0 -and $now - $r.LastSyncMs -lt $script:SyncMs) { return }
        $batch = @($r) + @($this.Remote.Values | Where-Object {
                $_ -ne $r -and $_.Launched -and $_.Remote.ssh -eq $r.Remote.ssh -and ($_.LastSyncMs -lt 0 -or $now - $_.LastSyncMs -ge $script:SyncMs / 2) } |
            Sort-Object Index)
        foreach ($b in $batch) { $b.LastSyncMs = $now }
        try {
            if ($batch.Count -eq 1) { $this.ApplyState($r, $this.RunRemote($r, $this.StateScript($r))); return }
            $text = ($batch | ForEach-Object { "& {`n$($this.StateScript($_))`n} | ForEach-Object { 'I$($_.Index) ' + `$_ }" }) -join "`n"
            $lines = @($this.RunRemote($r, $text) -split "`n")
        } catch {
            foreach ($b in $batch) { $this.SyncFailed($b, $now, $_.Exception.Message) }
            return
        }
        foreach ($b in $batch) {
            $mine = @($lines | Where-Object { $_.StartsWith("I$($b.Index) ") } | ForEach-Object { $_.Substring("I$($b.Index) ".Length) })
            try { $this.ApplyState($b, ($mine -join "`n")) } catch { $this.SyncFailed($b, $now, $_.Exception.Message) }
        }
    }

    [void] SyncFailed([E2eRemoteInstance]$r, [long]$now, [string]$why) {
        $r.SyncFailures++
        $since = if ($r.LastSyncOkMs -ge 0) { $now - $r.LastSyncOkMs } else { 0 }
        if ($r.SyncFailures -ge $script:SyncFailuresMax -or $since -ge $script:SyncStaleMs) {
            throw "instance $($r.Index) on $($r.Remote.machine): no mirror for $($r.SyncFailures) tries ($since ms): $why"
        }
        $this.Report("instance $($r.Index) on $($r.Remote.machine): mirror try failed ($($r.SyncFailures) in a row), keeping the last state")
    }

    # The remote half of a sync, as script text: prints one line of state JSON (ApplyState reads it).
    [string] StateScript([E2eRemoteInstance]$r) { return $this.StateScript($r, '') }

    # $afterLogs runs between reading the logs and reporting press.txt (a press: the lines it returns were all logged
    # before the press was written, and the press state is the one after it).
    [string] StateScript([E2eRemoteInstance]$r, [string]$afterLogs) {
        $offsets = ($script:LogFiles | ForEach-Object { "'$_' = $([long]$r.Offsets[$_])" }) -join '; '
        return @"
`$data = $(ConvertTo-E2eLiteral $r.Remote.data)
`$offsets = @{ $offsets }
`$logs = @{}
foreach (`$name in `$offsets.Keys) {
    `$path = Join-Path `$data `$name
    if (-not (Test-Path -LiteralPath `$path)) { continue }
    `$fs = [IO.File]::Open(`$path, 'Open', 'Read', 'ReadWrite, Delete')
    try {
        `$from = [long]`$offsets[`$name]
        if (`$fs.Length -lt `$from) { `$from = 0 }
        `$bytes = [byte[]]::new([Math]::Min(`$fs.Length - `$from, 4MB))
        [void]`$fs.Seek(`$from, 'Begin'); `$n = `$fs.Read(`$bytes, 0, `$bytes.Length)
        `$logs[`$name] = @{ from = `$from; b64 = [Convert]::ToBase64String(`$bytes, 0, `$n) }
    } finally { `$fs.Dispose() }
}
$afterLogs
`$alive = [bool](Get-Process -Id $(@($r.GamePid, $r.LauncherPid | Where-Object { $_ }) -join ',') -ErrorAction SilentlyContinue)
`$game = if ($($r.GamePid)) { $($r.GamePid) } else { [int](Get-CimInstance Win32_Process -Filter "ParentProcessId=$($r.LauncherPid) AND Name='SFTK.exe'" | Select-Object -First 1 -ExpandProperty ProcessId) }
`$tiled = ''
$($this.TileScript($r))
@{ logs = `$logs; press = (Test-Path -LiteralPath (Join-Path `$data 'press.txt')); alive = `$alive; game = `$game; tiled = `$tiled } | ConvertTo-Json -Depth 4 -Compress
"@
    }

    # Part of the state script while the window is not at its tile yet (several games on one desktop, remote.tile): the
    # answer to the last tile request in `$tiled, or a new request to the shot agent (ShotAgent.ps1, which is in the
    # game's session) once the game's pid is known. 'none' (no window yet) asks again on the next round trip.
    [string] TileScript([E2eRemoteInstance]$r) {
        if ($r.Tiled -or -not $r.Remote['tile'] -or -not $r.GamePid -or -not $r.ShotAgent) { return '' }
        $rect = @($r.Remote.tile | ForEach-Object { [int]$_ }) -join ', '
        return @"
`$queue = $(ConvertTo-E2eLiteral $this.ShotQueue($r))
`$done = Join-Path `$queue 'tile.done'
if (Test-Path -LiteralPath `$done) { `$tiled = Get-Content -LiteralPath `$done -Raw; Remove-Item -LiteralPath `$done -Force }
elseif (-not (Test-Path -LiteralPath (Join-Path `$queue 'tile.req'))) {
    [IO.File]::WriteAllText((Join-Path `$queue 'tile.req.tmp'), (@{ pid = $($r.GamePid); rect = @($rect) } | ConvertTo-Json -Compress))
    [IO.File]::Move((Join-Path `$queue 'tile.req.tmp'), (Join-Path `$queue 'tile.req'), `$true)
}
"@
    }

    # Mirrors what the state JSON says the logs gained, and takes its press, alive and game pid.
    [void] ApplyState([E2eRemoteInstance]$r, [string]$json) {
        $line = @($json -split "`n" | Where-Object { $_.TrimStart().StartsWith('{') }) | Select-Object -Last 1
        if (-not $line) { throw "instance $($r.Index) on $($r.Remote.machine): no state in the reply: $json" }
        $state = $line | ConvertFrom-Json -AsHashtable
        $r.SyncFailures = 0
        $r.LastSyncOkMs = $this.NowMs()
        foreach ($name in $state.logs.Keys) {
            $chunk = $state.logs[$name]
            $bytes = [Convert]::FromBase64String($chunk.b64)
            $mirror = Join-Path $this.Instances[$r.Index].Data $name
            if ([long]$chunk.from -lt [long]$r.Offsets[$name]) { [IO.File]::WriteAllBytes($mirror, [byte[]]@()) }   # rewritten there
            $fs = [IO.File]::Open($mirror, 'Append', 'Write', 'ReadWrite')
            try { $fs.Write($bytes, 0, $bytes.Length) } finally { $fs.Dispose() }
            $r.Offsets[$name] = [long]$chunk.from + $bytes.Length
        }
        $r.PressPending = [bool]$state.press
        $r.Alive = [bool]$state.alive
        if ($state.game) { $r.GamePid = [int]$state.game }
        $tiled = [string]$state['tiled']
        if ($tiled -like 'tiled *') { $r.Tiled = $true; $this.Report("instance $($r.Index) on $($r.Remote.machine): window $($tiled.Trim())") }
        elseif ($tiled -like 'error *') { $r.Tiled = $true; $this.Report("instance $($r.Index) on $($r.Remote.machine): its window was not tiled ($($tiled.Trim()))") }
    }

    [string[]] ReadNewLines([int]$i, [string]$log) {
        if ($this.Remote.ContainsKey($i)) { $this.Sync($this.Remote[$i], $false) }
        return ([E2eLiveIo]$this).ReadNewLines($i, $log)
    }

    [bool] PressPending([int]$i) {
        if (-not $this.Remote.ContainsKey($i)) { return ([E2eLiveIo]$this).PressPending($i) }
        $r = $this.Remote[$i]
        $this.Sync($r, $false)
        return $r.PressPending
    }

    [void] WritePress([int]$i, [string]$mask) {
        if (-not $this.Remote.ContainsKey($i)) { ([E2eLiveIo]$this).WritePress($i, $mask); return }
        $r = $this.Remote[$i]
        # Written whole, then renamed, as on DEV: the sidecar never reads half a file. The same round trip syncs, so a
        # press costs one call, not a write and then a sync. The logs are read before the write, so every line this
        # reply brings was logged before the press (the flow's waits after a press need lines from after it).
        $reply = $this.RunRemote($r, $this.StateScript($r, @"
`$press = Join-Path $(ConvertTo-E2eLiteral $r.Remote.data) 'press.txt'
[IO.File]::WriteAllText("`$press.tmp", $(ConvertTo-E2eLiteral $mask)); [IO.File]::Move("`$press.tmp", `$press, `$true)
"@))
        $r.LastSyncMs = $this.NowMs()
        $r.PressPending = $true
        try { $this.ApplyState($r, $reply) }
        catch { $r.SyncFailures++; $this.Report("instance $i on $($r.Remote.machine): the press went, its state did not: $($_.Exception.Message)") }
    }

    [bool] Launch([int]$i, [hashtable]$vars) {
        if (-not $this.Remote.ContainsKey($i)) { return ([E2eLiveIo]$this).Launch($i, $vars) }
        $r = $this.Remote[$i]
        $p = $this.Plan.instances[$i]
        $text = Format-E2eEnvFile $p.env $vars "written by scripts/e2e/Invoke-E2e.ps1: $($this.Plan.scenario)/$($this.Plan.cell) instance $i on $($r.Remote.machine)"
        if ($null -eq $text) { return $false }
        [IO.File]::WriteAllText((Join-Path $this.Instances[$i].Bin 'sfxt.env'), $text)
        $bin = $r.Remote.bin
        $launcher = Join-Path $bin 'sfxt-ember-launcher.exe'
        $cmd = "@cd /d `"$bin`"`r`n@start `"`" `"$launcher`" --game `"$($r.Remote.gameDir)`"`r`n"
        $out = $this.RunRemote($r, @"
`$bin = $(ConvertTo-E2eLiteral $bin)
[IO.File]::WriteAllText((Join-Path `$bin 'sfxt.env'), $(ConvertTo-E2eLiteral $text))
[IO.File]::WriteAllText((Join-Path `$bin 'run.cmd'), $(ConvertTo-E2eLiteral $cmd))
`$principal = New-ScheduledTaskPrincipal -UserId $(ConvertTo-E2eLiteral $r.Remote.user) -LogonType Interactive
$($this.ShotAgentScript($r))
`$action = New-ScheduledTaskAction -Execute (Join-Path `$bin 'run.cmd')
Register-ScheduledTask -TaskName 'SfxtE2e$i' -Action `$action -Principal `$principal -Force | Out-Null
Start-ScheduledTask -TaskName 'SfxtE2e$i'
`$deadline = (Get-Date).AddSeconds($script:TaskStartSeconds)
while ((Get-Date) -lt `$deadline) {
    `$p = Get-CimInstance Win32_Process -Filter "Name='sfxt-ember-launcher.exe'" | Where-Object ExecutablePath -EQ $(ConvertTo-E2eLiteral $launcher) | Select-Object -First 1
    if (`$p) { "pid " + `$p.ProcessId; return }
    Start-Sleep -Milliseconds 200
}
"not started"
"@)
        $r.ShotAgent = $out -match 'shot agent up'
        if ($out -match 'shot agent missing') { $this.Report("instance $i on $($r.Remote.machine): the shot agent did not start (task SfxtE2eShot$i); its shots will be missing") }
        if ($out -notmatch '\bpid (\d+)') { throw "instance $i did not start on $($r.Remote.machine) through the scheduled task SfxtE2e$i" }
        $r.LauncherPid = [int]$Matches[1]
        $r.Launched = $true
        $r.Alive = $true
        $r.LastSyncOkMs = $this.NowMs()
        return $true
    }

    [bool] Alive([int]$i) {
        if (-not $this.Remote.ContainsKey($i)) { return ([E2eLiveIo]$this).Alive($i) }
        $r = $this.Remote[$i]
        $this.Sync($r, $false)
        return $r.Launched -and $r.Alive
    }

    [void] Kill([int]$i) {
        if (-not $this.Remote.ContainsKey($i)) { ([E2eLiveIo]$this).Kill($i); return }
        $r = $this.Remote[$i]
        $this.MarkDrop($i)
        $this.Instances[$i].Dropped = $true
        $r.Killed = $true
        $this.StopRemote($r)
    }

    # The others' marks from fresh mirrors: one up to SyncMs old would count XSessionModify lines from before the drop.
    [void] MarkDrop([int]$i) {
        foreach ($r in $this.Remote.Values) { if ($r.Index -ne $i) { $this.Sync($r, $true) } }
        ([E2eLiveIo]$this).MarkDrop($i)
    }

    # The local games' bridges and the remote ones, all asked before any is waited for (E2eLiveIo.StopBridges). A remote
    # one goes through a scheduled task in the test PC's desktop session (Get-E2eBridgeStopScript): ssh is not in the
    # game's session, and a console is attached only within one.
    [void] StopBridges() {
        $local = $this.StartBridgeStops()
        # A hub run's games spawn no bridge: the hub prints the STATS (StopHub).
        foreach ($r in @($this.Remote.Values | Where-Object { $this.Plan.transport -ne 'hub' })) {
            if (-not $r.Launched -or $r.Killed -or -not $r.Alive -or -not $r.GamePid) { continue }
            $text = Get-E2eBridgeStopScript -Index $r.Index -Helper (Join-Path $r.Remote.tools 'Stop-E2eBridge.ps1') -GamePid $r.GamePid -Data $r.Remote.data -User $r.Remote.user
            try {
                foreach ($l in @($this.RunRemote($r, $text) -split "`r?`n" | Where-Object { $_ })) { $this.Report("instance $($r.Index) on $($r.Remote.machine): $l") }
            } catch { $this.Report("instance $($r.Index) on $($r.Remote.machine): the bridge stop failed: $($_.Exception.Message)") }
        }
        $this.FinishBridgeStops($local)
    }

    [void] StopRemote([E2eRemoteInstance]$r) {
        if (-not $r.Launched) { return }
        # Only the pids this run started there.
        [void]$this.RunRemote($r, "Stop-Process -Id $(@($r.GamePid, $r.LauncherPid | Where-Object { $_ }) -join ',') -Force -ErrorAction SilentlyContinue")
    }

    # --- the hub on the games' machine (plan.hub.remote: every game of the run is there) ---

    # Starts HubRun.ps1 in that machine's console session as the task SfxtE2eHub (an ssh session's processes end with
    # it), with the hub's words in hub.args.json beside its log, and waits for its LINK line.
    [void] StartHub() {
        $h = $this.Plan.hub.remote
        $words = @($this.Plan.hub.args | ForEach-Object { if ($_ -match '[\s;&|<>^"]') { '"' + $_ + '"' } else { $_ } }) -join ' '
        $runArgs = '--headless pwsh.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + (Join-Path $h.tools 'HubRun.ps1') +
            '" -Exe "' + $h.exe + '" -ArgumentsFile "' + "$($h.log).args" + '" -Log "' + $h.log + '" -Stop "' + "$($h.log).stop" + '"'
        $out = Invoke-E2eRemote $h.ssh @"
`$log = $(ConvertTo-E2eLiteral $h.log)
New-Item -ItemType Directory -Force (Split-Path `$log) | Out-Null
Remove-Item -LiteralPath `$log, "`$log.stop", "`$log.run" -Force -ErrorAction SilentlyContinue
[IO.File]::WriteAllText("`$log.args", $(ConvertTo-E2eLiteral $words))
`$principal = New-ScheduledTaskPrincipal -UserId $(ConvertTo-E2eLiteral $h.user) -LogonType Interactive
`$action = New-ScheduledTaskAction -Execute 'conhost.exe' -Argument $(ConvertTo-E2eLiteral $runArgs)
Register-ScheduledTask -TaskName 'SfxtE2eHub' -Action `$action -Principal `$principal -Force | Out-Null
Start-ScheduledTask -TaskName 'SfxtE2eHub'
`$until = (Get-Date).AddSeconds(20)
while ((Get-Date) -lt `$until) {
    `$link = Get-Content -LiteralPath `$log -ErrorAction SilentlyContinue | Where-Object { `$_ -like 'LINK *' } | Select-Object -First 1
    if (`$link) { "hub `$link"; return }
    Start-Sleep -Milliseconds 200
}
'hub not up: ' + ((Get-Content -LiteralPath `$log, "`$log.run" -ErrorAction SilentlyContinue) -join ' | ')
"@
        $up = $out | Where-Object { $_ -like 'hub LINK *' }
        if (-not $up) { throw "the hub did not start on $($h.machine): $($out -join ' ')" }
        $this.HubUp = $true
        $this.Report("hub on $($h.machine): $($up.Substring(4)) ($($this.Plan.hub.args -join ' '))")
    }

    # Asks the hub to leave (HubRun.ps1 closes its stdin: STATS), waits for it, removes its task, and brings hub.log
    # (and HubRun.ps1's own lines, hub.log.run) back into the run folder, where the verdict reads it.
    [void] StopHub() {
        $h = $this.Plan.hub.remote
        if ($this.HubUp) {
            $out = Invoke-E2eRemote $h.ssh @"
`$log = $(ConvertTo-E2eLiteral $h.log)
Set-Content -LiteralPath "`$log.stop" -Value stop
`$until = (Get-Date).AddSeconds(15)
while ((Get-Date) -lt `$until -and -not ((Get-Content -LiteralPath "`$log.run" -ErrorAction SilentlyContinue) -match 'hub (exited|killed)')) { Start-Sleep -Milliseconds 200 }
Get-Content -LiteralPath "`$log.run" -ErrorAction SilentlyContinue
"@
            foreach ($l in $out) { $this.Report("hub on $($h.machine): $l") }
            $this.HubUp = $false
        }
        [void](Invoke-E2eRemote $h.ssh "Unregister-ScheduledTask -TaskName 'SfxtE2eHub' -Confirm:`$false -ErrorAction SilentlyContinue")
        foreach ($name in 'hub.log', 'hub.log.run') {
            $path = Join-Path (Split-Path $h.log) $name
            $o = & wsl @script:Scp -p "$($h.ssh):$($path -replace '\\', '/')" "$(ConvertTo-E2eWslPath $this.Run)/" 2>&1
            if ($LASTEXITCODE -and $name -eq 'hub.log') { $this.Report("hub on $($h.machine): hub.log did not come back: $($o -join ' ')") }
        }
    }

    # The shot agent's queue: <tools>\queue (ShotAgent.ps1 describes the requests and answers).
    [string] ShotQueue([E2eRemoteInstance]$r) { return Join-Path $r.Remote.tools 'queue' }

    # Stops the shot agent: asked to stop, then its process ended if it still runs after 3 s (it exits by itself too
    # once its queue folder is gone). Its 'exits' line is in its log once this returns.
    [string] StopShotAgentScript([E2eRemoteInstance]$r) {
        return @"
`$queue = $(ConvertTo-E2eLiteral $this.ShotQueue($r))
if (Test-Path -LiteralPath `$queue) {
    Set-Content -LiteralPath (Join-Path `$queue 'stop') -Value stop
    `$agentPid = Get-Content -LiteralPath (Join-Path `$queue 'agent.pid') -ErrorAction SilentlyContinue
    if (`$agentPid) {
        `$until = (Get-Date).AddSeconds(3)
        while ((Get-Process -Id `$agentPid -ErrorAction SilentlyContinue) -and (Get-Date) -lt `$until) { Start-Sleep -Milliseconds 100 }
        Get-Process -Id `$agentPid -ErrorAction SilentlyContinue | Where-Object ProcessName -EQ 'pwsh' | Stop-Process -Force -ErrorAction SilentlyContinue
    }
}
"@
    }

    # Part of the launch script (it has $principal): starts ShotAgent.ps1 in the console session before the game, as
    # its own scheduled task, under a headless conhost so no window ever opens over the game. Every shot then is one
    # request file, taken at once; a task and a pwsh per shot opened a window that took the focus from the
    # fullscreen game (black pictures, run 20261109-0256-m1-2pc-run2). Its log is data\shot-agent.log, so it comes
    # back with the data. Prints 'shot agent up' or 'shot agent missing'; the launch goes on either way (a picture
    # never fails a run).
    [string] ShotAgentScript([E2eRemoteInstance]$r) {
        $i = $r.Index
        return @"
`$queue = $(ConvertTo-E2eLiteral $this.ShotQueue($r))
New-Item -ItemType Directory -Force `$queue | Out-Null
`$agentArgs = '--headless pwsh.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + (Join-Path $(ConvertTo-E2eLiteral $r.Remote.tools) 'ShotAgent.ps1') + '" -Queue "' + `$queue + '" -Log "' + (Join-Path $(ConvertTo-E2eLiteral $r.Remote.data) 'shot-agent.log') + '"'
`$agent = New-ScheduledTaskAction -Execute 'conhost.exe' -Argument `$agentArgs
Register-ScheduledTask -TaskName 'SfxtE2eShot$i' -Action `$agent -Principal `$principal -Force | Out-Null
Start-ScheduledTask -TaskName 'SfxtE2eShot$i'
`$agentUntil = (Get-Date).AddSeconds(15)
while (-not (Test-Path -LiteralPath (Join-Path `$queue 'agent.pid')) -and (Get-Date) -lt `$agentUntil) { Start-Sleep -Milliseconds 200 }
if (Test-Path -LiteralPath (Join-Path `$queue 'agent.pid')) { 'shot agent up' } else { 'shot agent missing' }
"@
    }

    [string] Shot([int]$i, [string]$name) {
        if (-not $this.Remote.ContainsKey($i)) { return ([E2eLiveIo]$this).Shot($i, $name) }
        $this.ShotHow = ''
        $r = $this.Remote[$i]
        if (-not $r.GamePid) { return $null }
        $inst = $this.Instances[$i]
        $inst.Shots++
        $file = '{0:d2}-{1}.png' -f $inst.Shots, $name
        # No agent (it did not start, or left a request unanswered): no ssh call, so the single-threaded runner does not
        # wait out the request time again for every shot (fail-<step> ones included). The numbering stays the same.
        if (-not $r.ShotAgent) {
            $this.Report("instance $i on $($r.Remote.machine): no picture $file (no shot agent)")
            return $null
        }
        $remoteFile = Join-Path $r.Remote.data "shots\$file"
        $id = [IO.Path]::GetFileNameWithoutExtension($file)
        # One round trip: the request, then its answer (the agent polls every 100 ms). The 15 s wait stays: the cost of
        # the first DXGI duplication on the test PC has not been measured.
        try {
            $reply = $this.RunRemote($r, @"
`$queue = $(ConvertTo-E2eLiteral $this.ShotQueue($r))
`$req = Join-Path `$queue '$id.req'
`$done = Join-Path `$queue '$id.done'
New-Item -ItemType Directory -Force (Split-Path $(ConvertTo-E2eLiteral $remoteFile)) | Out-Null
[IO.File]::WriteAllText("`$req.tmp", (@{ pid = $($r.GamePid); path = $(ConvertTo-E2eLiteral $remoteFile) } | ConvertTo-Json -Compress))
[IO.File]::Move("`$req.tmp", `$req, `$true)
`$until = (Get-Date).AddSeconds(15)
while (-not (Test-Path -LiteralPath `$done) -and (Get-Date) -lt `$until) { Start-Sleep -Milliseconds 100 }
if (Test-Path -LiteralPath `$done) { 'shot: ' + (Get-Content -LiteralPath `$done -Raw); Remove-Item -LiteralPath `$done -Force }
else { Remove-Item -LiteralPath `$req -Force -ErrorAction SilentlyContinue; 'shot: no answer from the agent in 15 s' }
"@)
            $answer = (@($reply -split "`n" | Where-Object { $_ -like 'shot: *' }) | Select-Object -Last 1) -replace '^shot: ', ''
            if ($answer -notmatch '^(print|duplicate|screen)') {
                # A dead or stuck agent costs one wait, not one per shot.
                if ($answer -like 'no answer from the agent*') { $r.ShotAgent = $false }
                $this.Report("instance $i on $($r.Remote.machine): no picture $file ($answer)")
                return $null
            }
            if ($answer -like '*-blank') { $this.Report("instance $i on $($r.Remote.machine): $file is all black ($answer)") }
            $local = Join-Path $inst.Data 'shots'
            New-Item -ItemType Directory -Force $local | Out-Null
            $out = & wsl @script:Scp -p "$($r.Remote.ssh):$($remoteFile -replace '\\', '/')" "$(ConvertTo-E2eWslPath $local)/" 2>&1
            if ($LASTEXITCODE) { return $null }
            $this.ShotHow = $answer.Trim()
            return Join-Path $local $file
        } catch {
            return $null   # a picture never fails a run
        }
    }
}

function Remove-E2eRemoteRun {
    <# A run that failed before its games started (Publish-E2eRemote, the hub): its remote run folders, so none is left. #>
    param([Parameter(Mandatory)][System.Collections.IDictionary]$Plan)
    foreach ($g in @($Plan.instances | Where-Object { $_['remote'] } | Group-Object { $_.remote.ssh })) {
        $r = $g.Group[0].remote
        try { [void](Invoke-E2eRemote $r.ssh "Remove-Item -LiteralPath $(ConvertTo-E2eLiteral $r.run) -Recurse -Force -ErrorAction SilentlyContinue") }
        catch { Write-Host "$($r.machine): the run folder $($r.run) stays: $($_.Exception.Message)" }
    }
}

function Complete-E2eRemote {    <#
    Ends the remote instances after Complete-E2eRun: notes which exited on their own, closes every game first (unless
    -KeepRunning; so no game sees another leave while it is still judged), then per instance brings data\ back whole
    over the mirror and removes its scheduled tasks, then stops the hub (a hub run on that machine) and brings hub.log
    back, removes each machine's remote run folder once every instance's data is back, and records the result in
    results.json.
    #>
    param([Parameter(Mandatory)][E2eTwoPcIo]$Io, [Parameter(Mandatory)][System.Collections.IDictionary]$Results, [switch]$KeepRunning)
    $remotes = @($Io.Remote.Values | Sort-Object Index)
    $problems = @{}
    foreach ($r in $remotes) {
        $entry = $Results.instances | Where-Object { $_.index -eq $r.Index }
        # A mirror that no longer answers still leaves the game to close and the task to remove.
        try { $Io.Sync($r, $true) } catch { $problems[$r.Index] = $_.Exception.Message }
        $entry.exitedEarly = $r.Launched -and -not $r.Alive -and -not $r.Killed
        $entry.exitDetail = if ($entry.exitedEarly) { "(on $($r.Remote.machine))" } else { '' }
        $entry.launcherPid = $r.LauncherPid
        $entry.gamePid = $r.GamePid
    }
    if (-not $KeepRunning) {
        foreach ($r in $remotes) { try { $Io.StopRemote($r) } catch { if (-not $problems[$r.Index]) { $problems[$r.Index] = $_.Exception.Message } } }
        foreach ($r in $remotes) {
            $entry = $Results.instances | Where-Object { $_.index -eq $r.Index }
            $agentStopped = $false
            try {
                # The shot agent stops before data\ comes back, so its log (data\shot-agent.log: how each picture was
                # taken, why one was not) has its last line too.
                [void](Invoke-E2eRemote $r.Remote.ssh $Io.StopShotAgentScript($r))
                $agentStopped = $true
                Copy-E2eFolderFromRemote $r.Remote.ssh $r.Remote.data $Io.Instances[$r.Index].Data
                $dumps = Invoke-E2eRemote $r.Remote.ssh @"
Get-ChildItem -LiteralPath (Join-Path `$env:LOCALAPPDATA 'CrashDumps') -Filter '*.dmp' -ErrorAction SilentlyContinue |
    Where-Object { `$_.Name -like '*.$($r.GamePid).dmp' -or `$_.Name -like '*.$($r.LauncherPid).dmp' } | ForEach-Object Name
"@
                $entry.dumps = @(@(Get-ChildItem -LiteralPath $Io.Instances[$r.Index].Data -Recurse -Filter *.dmp -ErrorAction SilentlyContinue | ForEach-Object Name) + @($dumps | Where-Object { $_ }))
            } catch {
                if (-not $problems[$r.Index]) { $problems[$r.Index] = $_.Exception.Message }
            } finally {
                try {
                    # The shot agent too, when the try above did not get to it.
                    [void](Invoke-E2eRemote $r.Remote.ssh @"
$(if (-not $agentStopped) { $Io.StopShotAgentScript($r) })
Unregister-ScheduledTask -TaskName 'SfxtE2e$($r.Index)' -Confirm:`$false -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName 'SfxtE2eShot$($r.Index)' -Confirm:`$false -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName 'SfxtE2eStop$($r.Index)' -Confirm:`$false -ErrorAction SilentlyContinue
"@)
                } catch { if (-not $problems[$r.Index]) { $problems[$r.Index] = $_.Exception.Message } }
            }
        }
        if ($Io.Plan.hub -and $Io.Plan.hub['remote']) {
            try { $Io.StopHub() } catch { Write-Host "hub on $($Io.Plan.hub.remote.machine): $($_.Exception.Message)" }
        }
        # Each machine's run folder holds every instance's data there: removed once all of it is back.
        foreach ($g in @($remotes | Group-Object { $_.Remote.ssh })) {
            $r = $g.Group[0]
            try { [void](Invoke-E2eRemote $r.Remote.ssh "Remove-Item -LiteralPath $(ConvertTo-E2eLiteral $r.Remote.run) -Recurse -Force -ErrorAction SilentlyContinue") }
            catch { Write-Host "$($r.Remote.machine): the run folder $($r.Remote.run) stays: $($_.Exception.Message)" }
        }
    }
    foreach ($r in $remotes) {
        if (-not $problems[$r.Index]) { continue }
        ($Results.instances | Where-Object { $_.index -eq $r.Index }).remoteProblem = $problems[$r.Index]
        Write-Host "instance $($r.Index) on $($r.Remote.machine): $($problems[$r.Index])"
    }
    # The ssh master connections (ControlPersist would close them after 10 idle minutes anyway).
    foreach ($ssh in @($remotes | ForEach-Object { $_.Remote.ssh } | Sort-Object -Unique)) {
        & wsl @script:Ssh -O exit $ssh 2>&1 | Out-Null
    }
    $Results | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $Io.Run 'results.json') -Encoding utf8
}

Export-ModuleMember -Function ConvertTo-E2eWslPath, Invoke-E2eRemote, Copy-E2eToRemote, Copy-E2eFromRemote, Copy-E2eFolderToRemote, Copy-E2eFolderFromRemote,
    Enter-E2eLock, Exit-E2eLock, Get-E2eBridgeRuleScript, Set-E2eRemoteBridgeRule, Get-E2eGameCopyScript, Test-E2eRemotePreflight, Remove-E2eRemoteRun,
    Publish-E2eRemote, Complete-E2eRemote
