using module .\Flow.psm1
using module .\E2e.psm1
# Two-machine scenarios (matrix.json "machines"): instances on DEV run as in E2e.psm1; an instance on the test PC
# (skill sfxt-testpc, fraccie@192.168.0.189) runs there, in its console session, through the same recipe:
#   - DEV holds D:\sfxt-re\tmp\testpc.lock (and desktop.lock for the DEV game) for the whole run;
#   - its package goes by scp through WSL to <binRoot>\e2e\<run>\i<n>\bin, beside its data folder;
#   - a scheduled task with an Interactive principal starts the launcher there (ssh has no desktop);
#   - one ssh call a second mirrors its logs into the local i<n>\data, so the flows and the verdict read local files;
#   - at the end the game is closed, the logs come back whole, the task is removed and the remote run folder deleted.
# Remote commands are PowerShell 7 scripts piped over ssh's stdin (no quoting through three shells).
Set-StrictMode -Version 3.0

$script:Ssh = @('-e', 'ssh', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=10')
$script:RemoteShell = 'pwsh -NoProfile -NonInteractive -Command "& ([scriptblock]::Create([Console]::In.ReadToEnd()))"'
# The mirror: one ssh round trip (about half a second) at most this often, whatever the flow loop asks.
$script:SyncMs = 1000
# The data folder's logs the flows read (E2eLiveIo.LogPath), by file name.
$script:LogFiles = 'sfxt.log', 'xlive.log', 'sfxt-launcher.log', 'bridge.log'
# The scheduled task's launcher must appear within this long, as Start-E2eViaTask allows on DEV.
$script:TaskStartSeconds = 15

# --- plan side (pure) --------------------------------------------------------------------------------------------

function Get-E2eMachine {
    <# A machine from matrix.json "machines" by name. 'dev' is this PC and has no entry. #>
    param([Parameter(Mandatory)][hashtable]$Matrix, [Parameter(Mandatory)][string]$Name)
    if (-not $Matrix['machines'] -or -not $Matrix.machines.ContainsKey($Name)) { throw "matrix.json has no machine '$Name'" }
    $Matrix.machines[$Name]
}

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
    $out = & wsl -e scp -o BatchMode=yes -r @files "${Ssh}:$($Remote -replace '\\', '/')/" 2>&1
    if ($LASTEXITCODE) { throw "scp to $Ssh`:$Remote failed: $($out -join "`n")" }
}

function Copy-E2eFromRemote {
    <# Copies a remote folder's contents into a local folder (created). A missing remote folder copies nothing. #>
    param([Parameter(Mandatory)][string]$Ssh, [Parameter(Mandatory)][string]$Remote, [Parameter(Mandatory)][string]$Local)
    New-Item -ItemType Directory -Force $Local | Out-Null
    $names = Invoke-E2eRemote $Ssh "if (Test-Path -LiteralPath $(ConvertTo-E2eLiteral $Remote)) { Get-ChildItem -LiteralPath $(ConvertTo-E2eLiteral $Remote) -Force | ForEach-Object Name }"
    if (-not $names) { return }
    $sources = @($names | ForEach-Object { "${Ssh}:$($Remote -replace '\\', '/')/$_" })
    $out = & wsl -e scp -o BatchMode=yes -r @sources "$(ConvertTo-E2eWslPath $Local)/" 2>&1
    if ($LASTEXITCODE) { throw "scp from $Ssh`:$Remote failed: $($out -join "`n")" }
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

function Test-E2eRemotePreflight {
    <# The test PC is reachable, runs the build matrix.json names, and has no game of anyone else's running. #>
    param([Parameter(Mandatory)][hashtable]$Matrix, [Parameter(Mandatory)][System.Collections.IDictionary]$Plan)
    foreach ($inst in @($Plan.instances | Where-Object { $_['remote'] })) {
        $r = $inst.remote
        $exe = Join-Path $r.gameDir 'SFTK.exe'
        $out = Invoke-E2eRemote $r.ssh @"
`$exe = $(ConvertTo-E2eLiteral $exe)
if (-not (Test-Path -LiteralPath `$exe)) { "missing `$exe" } else { "sha " + (Get-FileHash -LiteralPath `$exe).Hash.ToLowerInvariant() }
`$running = @(Get-Process SFTK -ErrorAction SilentlyContinue)
if (`$running) { "running " + (`$running.Id -join ',') }
"@
        $problems = @()
        $sha = $out | Where-Object { $_ -like 'sha *' } | ForEach-Object { $_.Substring(4) }
        if ($out -like 'missing *') { $problems += "$($r.machine): $exe not found" }
        elseif ($sha -ne $Matrix.game.sha256) { $problems += "$($r.machine): $exe is sha256 $sha, not $($Matrix.game.build)" }
        $running = $out | Where-Object { $_ -like 'running *' }
        if ($running) { $problems += "$($r.machine): SFTK is already running ($running)" }
        if ($problems) { throw "preflight failed:`n  " + ($problems -join "`n  ") }
    }
}

function Publish-E2eRemote {
    <# Copies each remote instance's package (i<n>\bin, with its sfxt.env) and the window module for shots. #>
    param([Parameter(Mandatory)][System.Collections.IDictionary]$Plan, [Parameter(Mandatory)][string]$Run)
    foreach ($inst in @($Plan.instances | Where-Object { $_['remote'] })) {
        $r = $inst.remote
        Copy-E2eToRemote $r.ssh (Join-Path $Run "i$($inst.index)\bin") $r.bin
        $tools = Join-Path $Run "i$($inst.index)\tools"
        New-Item -ItemType Directory -Force $tools | Out-Null
        Copy-Item (Join-Path $PSScriptRoot 'GameWindow.psm1') $tools
        Set-Content -LiteralPath (Join-Path $tools 'shot.ps1') -Encoding utf8 -Value @'
param([int]$ProcessId, [string]$Path)
Import-Module (Join-Path $PSScriptRoot 'GameWindow.psm1')
[void](Save-GameShot -ProcessId $ProcessId -Path $Path)
'@
        Copy-E2eToRemote $r.ssh $tools $r.tools
        [void](Invoke-E2eRemote $r.ssh "New-Item -ItemType Directory -Force $(ConvertTo-E2eLiteral $r.data) | Out-Null")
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
    [bool]$Killed
}

class E2eTwoPcIo : E2eLiveIo {
    [hashtable]$Remote = @{}    # instance index -> E2eRemoteInstance

    E2eTwoPcIo([string]$run, [System.Collections.IDictionary]$plan, [string]$gameDir, [string]$startMode) : base($run, $plan, $gameDir, $startMode) {
        foreach ($p in $plan.instances) {
            if ($p['remote']) { $this.Remote[[int]$p.index] = [E2eRemoteInstance]@{ Index = $p.index; Remote = $p.remote } }
        }
    }

    [string] RunRemote([E2eRemoteInstance]$r, [string]$script) { return (Invoke-E2eRemote $r.Remote.ssh $script) -join "`n" }

    # One round trip: what each log gained, whether press.txt is still there, and whether the game is up.
    [void] Sync([E2eRemoteInstance]$r, [bool]$force) {
        if (-not $r.Launched) { return }
        $now = $this.NowMs()
        if (-not $force -and $r.LastSyncMs -ge 0 -and $now - $r.LastSyncMs -lt $script:SyncMs) { return }
        $r.LastSyncMs = $now
        $offsets = ($script:LogFiles | ForEach-Object { "'$_' = $([long]$r.Offsets[$_])" }) -join '; '
        $json = $this.RunRemote($r, @"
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
`$alive = [bool](Get-Process -Id $(@($r.GamePid, $r.LauncherPid | Where-Object { $_ }) -join ',') -ErrorAction SilentlyContinue)
`$game = if ($($r.GamePid)) { $($r.GamePid) } else { [int](Get-CimInstance Win32_Process -Filter "ParentProcessId=$($r.LauncherPid) AND Name='SFTK.exe'" | Select-Object -First 1 -ExpandProperty ProcessId) }
@{ logs = `$logs; press = (Test-Path -LiteralPath (Join-Path `$data 'press.txt')); alive = `$alive; game = `$game } | ConvertTo-Json -Depth 4 -Compress
"@)
        $state = $json | ConvertFrom-Json -AsHashtable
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
        # Written whole, then renamed, as on DEV: the sidecar never reads half a file.
        [void]$this.RunRemote($r, @"
`$press = Join-Path $(ConvertTo-E2eLiteral $r.Remote.data) 'press.txt'
[IO.File]::WriteAllText("`$press.tmp", $(ConvertTo-E2eLiteral $mask)); [IO.File]::Move("`$press.tmp", `$press, `$true)
"@)
        $r.PressPending = $true
        $r.LastSyncMs = $this.NowMs()   # the next look at press.txt is a fresh one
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
`$action = New-ScheduledTaskAction -Execute (Join-Path `$bin 'run.cmd')
`$principal = New-ScheduledTaskPrincipal -UserId $(ConvertTo-E2eLiteral $r.Remote.user) -LogonType Interactive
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
        if ($out -notmatch 'pid (\d+)') { throw "instance $i did not start on $($r.Remote.machine) through the scheduled task SfxtE2e$i" }
        $r.LauncherPid = [int]$Matches[1]
        $r.Launched = $true
        $r.Alive = $true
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
        $this.Instances[$i].Dropped = $true
        $r.Killed = $true
        $this.StopRemote($r)
    }

    [void] StopRemote([E2eRemoteInstance]$r) {
        if (-not $r.Launched) { return }
        # Only the pids this run started there.
        [void]$this.RunRemote($r, "Stop-Process -Id $(@($r.GamePid, $r.LauncherPid | Where-Object { $_ }) -join ',') -Force -ErrorAction SilentlyContinue")
    }

    [string] Shot([int]$i, [string]$name) {
        if (-not $this.Remote.ContainsKey($i)) { return ([E2eLiveIo]$this).Shot($i, $name) }
        $r = $this.Remote[$i]
        if (-not $r.GamePid) { return $null }
        $inst = $this.Instances[$i]
        $inst.Shots++
        $file = '{0:d2}-{1}.png' -f $inst.Shots, $name
        $remoteFile = Join-Path $r.Remote.data "shots\$file"
        # PrintWindow needs the desktop the game is on: the shot runs as a task in the console session too.
        try {
            [void]$this.RunRemote($r, @"
`$out = $(ConvertTo-E2eLiteral $remoteFile)
New-Item -ItemType Directory -Force (Split-Path `$out) | Out-Null
`$action = New-ScheduledTaskAction -Execute 'pwsh.exe' -Argument ('-NoProfile -WindowStyle Hidden -File "' + (Join-Path $(ConvertTo-E2eLiteral $r.Remote.tools) 'shot.ps1') + '" -ProcessId $($r.GamePid) -Path "' + `$out + '"')
`$principal = New-ScheduledTaskPrincipal -UserId $(ConvertTo-E2eLiteral $r.Remote.user) -LogonType Interactive
Register-ScheduledTask -TaskName 'SfxtE2eShot$i' -Action `$action -Principal `$principal -Force | Out-Null
Start-ScheduledTask -TaskName 'SfxtE2eShot$i'
`$deadline = (Get-Date).AddSeconds(15)
while (-not (Test-Path -LiteralPath `$out) -and (Get-Date) -lt `$deadline) { Start-Sleep -Milliseconds 250 }
Start-Sleep -Milliseconds 500
Unregister-ScheduledTask -TaskName 'SfxtE2eShot$i' -Confirm:`$false
"@)
            $local = Join-Path $inst.Data 'shots'
            New-Item -ItemType Directory -Force $local | Out-Null
            $out = & wsl -e scp -o BatchMode=yes "$($r.Remote.ssh):$($remoteFile -replace '\\', '/')" "$(ConvertTo-E2eWslPath $local)/" 2>&1
            if ($LASTEXITCODE) { return $null }
            return Join-Path $local $file
        } catch {
            return $null   # a picture never fails a run
        }
    }
}

function Complete-E2eRemote {
    <#
    Ends the remote instances after Complete-E2eRun: notes which exited on their own, closes the game (unless
    -KeepRunning), brings data\ back whole over the mirror, removes the scheduled task and the remote run folder, and
    records the result in results.json.
    #>
    param([Parameter(Mandatory)][E2eTwoPcIo]$Io, [Parameter(Mandatory)][System.Collections.IDictionary]$Results, [switch]$KeepRunning)
    foreach ($r in $Io.Remote.Values) {
        $entry = $Results.instances | Where-Object { $_.index -eq $r.Index }
        $problem = $null
        try {
            $Io.Sync($r, $true)
            $entry.exitedEarly = $r.Launched -and -not $r.Alive -and -not $r.Killed
            $entry.exitDetail = if ($entry.exitedEarly) { "(on $($r.Remote.machine))" } else { '' }
            $entry.launcherPid = $r.LauncherPid
            $entry.gamePid = $r.GamePid
            if ($KeepRunning) { continue }
            $Io.StopRemote($r)
            Copy-E2eFromRemote $r.Remote.ssh $r.Remote.data $Io.Instances[$r.Index].Data
            $dumps = Invoke-E2eRemote $r.Remote.ssh @"
Get-ChildItem -LiteralPath (Join-Path `$env:LOCALAPPDATA 'CrashDumps') -Filter '*.dmp' -ErrorAction SilentlyContinue |
    Where-Object { `$_.Name -like '*.$($r.GamePid).dmp' -or `$_.Name -like '*.$($r.LauncherPid).dmp' } | ForEach-Object Name
"@
            $entry.dumps = @(@(Get-ChildItem -LiteralPath $Io.Instances[$r.Index].Data -Recurse -Filter *.dmp -ErrorAction SilentlyContinue | ForEach-Object Name) + @($dumps | Where-Object { $_ }))
        } catch {
            $problem = $_.Exception.Message
        } finally {
            if (-not $KeepRunning) {
                try {
                    [void](Invoke-E2eRemote $r.Remote.ssh @"
Unregister-ScheduledTask -TaskName 'SfxtE2e$($r.Index)' -Confirm:`$false -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName 'SfxtE2eShot$($r.Index)' -Confirm:`$false -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $(ConvertTo-E2eLiteral $r.Remote.run) -Recurse -Force -ErrorAction SilentlyContinue
"@)
                } catch { if (-not $problem) { $problem = $_.Exception.Message } }
            }
        }
        if ($problem) {
            $entry.remoteProblem = $problem
            Write-Host "instance $($r.Index) on $($r.Remote.machine): $problem"
        }
    }
    $Results | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $Io.Run 'results.json') -Encoding utf8
}

Export-ModuleMember -Function Get-E2eMachine, ConvertTo-E2eWslPath, Invoke-E2eRemote, Copy-E2eToRemote, Copy-E2eFromRemote,
    Enter-E2eLock, Exit-E2eLock, Test-E2eRemotePreflight, Publish-E2eRemote, Complete-E2eRemote
