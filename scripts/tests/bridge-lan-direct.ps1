param(
    [string]$Bridge = '',                              # default out\bridge\release\sfxt-bridge.exe under the checkout
    [string]$Ssh = 'fraccie@192.168.0.189',            # the test PC (skill sfxt-testpc)
    [string]$RemoteBin = 'E:\GAMES\sfxt-bin\e2e\bin\i1',   # the fixed folder its firewall rule allows (TestPc.psm1)
    [string]$Lock = 'D:\sfxt-re\tmp\testpc.lock',
    [ValidateSet('dev-hosts', 'testpc-hosts', 'both')]
    [string]$Direction = 'both',
    [int]$Seconds = 30,                                # how long the guest stays in the room
    [string]$Out = '',                                 # where the four logs go; default a folder under %TEMP%
    [switch]$NoRule,                                   # leave the firewall as it is (a baseline)
    [switch]$IdOnly                                    # the guest dials the node id alone, as tickets were before
)
# Two sfxt-bridge processes and no game: a host on one PC and a guest on the other, over Iroh (not --local), to show
# that two machines on one LAN end up on a direct path, not on the relay (the 2-PC M1 run of 2026-11-09 stayed on the
# relay at ~81 ms). Each bridge logs every path change (quic_link::watch_paths); a direction passes when both of its
# bridges' last path line is `-> direct <LAN address>` with an rtt under 20 ms. No xlive is attached: the bridges
# only connect, which is all a path needs.
#   scripts\tests\bridge-lan-direct.ps1 [-Direction dev-hosts|testpc-hosts|both] [-Seconds 30]
# It needs the test PC (it takes testpc.lock, and keeps the one inbound UDP rule for <RemoteBin>\sfxt-bridge.exe
# there), so it is not a ctest. DEV must allow the bridge's UDP in too (its Private profile is off here).
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
Import-Module (Join-Path $root 'scripts\e2e\TestPc.psm1') -Force
if (-not $Bridge) { $Bridge = Join-Path $root 'out\bridge\release\sfxt-bridge.exe' }
$Bridge = (Resolve-Path -LiteralPath $Bridge).Path
if (-not $Out) { $Out = Join-Path ([IO.Path]::GetTempPath()) "sfxt-lan-direct-$(Get-Date -Format yyyyMMdd-HHmmss)" }
New-Item -ItemType Directory -Force $Out | Out-Null
$remoteExe = Join-Path $RemoteBin 'sfxt-bridge.exe'
$remoteLogs = 'E:\GAMES\sfxt-bin\e2e\lan-direct'
$lit = { param([string]$s) "'" + $s.Replace("'", "''") + "'" }

# A bridge with its stdin held open (closing it is how a bridge leaves, I5) and its stdout and stderr in one file,
# through cmd so the file is written as the bridge goes. As script text, so the test PC runs the same code.
$starter = @'
function Start-Bridge([string]$Exe, [string]$Arguments, [string]$Log) {
    $psi = [Diagnostics.ProcessStartInfo]::new($env:ComSpec, "/d /c `"`"$Exe`" $Arguments > `"$Log`" 2>&1`"")
    $psi.UseShellExecute = $false
    $psi.RedirectStandardInput = $true
    $psi.CreateNoWindow = $true
    [Diagnostics.Process]::Start($psi)
}
function Stop-Bridge($Process) {
    $Process.StandardInput.Close()
    if (-not $Process.WaitForExit(8000)) { $Process.Kill($true) }
}
function Wait-Ticket([string]$Log, [int]$Seconds) {
    $deadline = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $deadline) {
        $line = Get-Content -LiteralPath $Log -ErrorAction SilentlyContinue | Where-Object { $_ -like 'TICKET *' } | Select-Object -First 1
        if ($line) { return $line.Substring(7) }
        Start-Sleep -Milliseconds 250
    }
    throw "no TICKET in $Log after $Seconds s"
}
'@
. ([scriptblock]::Create($starter))

# The last path line of a log: passes on a direct LAN path with a small rtt.
function Test-DirectPath([string]$Name, [string[]]$Lines) {
    $paths = @($Lines | Where-Object { $_ -match 'sfxt-bridge: path to .*: .* -> ' })
    $connected = @($Lines | Where-Object { $_ -match 'sfxt-bridge: (guest )?connected: ' })
    Write-Host "  $Name connected: $(if ($connected) { $connected[0] -replace '^.*connected: ' } else { 'never' })"
    foreach ($p in $paths) { Write-Host "  $Name $($p -replace '^sfxt-bridge: ')" }
    $last = $paths | Select-Object -Last 1
    # A connection that came up direct has no change to log: its connect line says so.
    if (-not $last -and $connected -and $connected[0] -match 'connected: (direct \S+), .*rtt Some\((\d+)\)') {
        $last = "-> $($Matches[1]), rtt $($Matches[2]) ms"
    }
    if (-not $last) { return "$Name`: no path line" }
    if ($last -notmatch '-> direct (192\.168\.\d+\.\d+|10\.\d+\.\d+\.\d+|172\.(1[6-9]|2\d|3[01])\.\d+\.\d+):\d+, rtt (\d+) ms') {
        return "$Name`: last path is not a direct LAN one: $last"
    }
    if ([int]$Matches[3] -ge 20) { return "$Name`: direct, but rtt $($Matches[3]) ms" }
    $null
}

$problems = @()
Enter-E2eLock -Path $Lock -Owner "bridge-lan-direct $PID"
try {
    # The same exe on both sides, at the test PC's fixed path, with its inbound rule.
    $stage = Join-Path $Out 'stage'
    New-Item -ItemType Directory -Force $stage | Out-Null
    Copy-Item -LiteralPath $Bridge $stage
    Copy-E2eToRemote $Ssh $stage $RemoteBin
    if (-not $NoRule) { Set-E2eRemoteBridgeRule -Ssh $Ssh -Bin $RemoteBin -Index 1 }
    [void](Invoke-E2eRemote $Ssh "New-Item -ItemType Directory -Force $(& $lit $remoteLogs) | Out-Null; Get-ChildItem -LiteralPath $(& $lit $remoteLogs) | Remove-Item -Force")

    foreach ($dir in $(if ($Direction -eq 'both') { 'dev-hosts', 'testpc-hosts' } else { $Direction })) {
        Write-Host "== $dir"
        $hostLog = Join-Path $Out "$dir-host.log"
        $guestLog = Join-Path $Out "$dir-guest.log"
        if ($dir -eq 'dev-hosts') {
            $h = Start-Bridge $Bridge 'host --base 17000' $hostLog
            try {
                $ticket = Wait-Ticket $hostLog 60
                if ($IdOnly) { $ticket = $ticket -replace '@.*$' }
                Write-Host "  ticket $ticket"
                $remote = Invoke-E2eRemote $Ssh @"
$starter
`$log = Join-Path $(& $lit $remoteLogs) 'guest.log'
`$p = Start-Bridge $(& $lit $remoteExe) $(& $lit "join $ticket --base 17100") `$log
Start-Sleep -Seconds $Seconds
Stop-Bridge `$p
Get-Content -LiteralPath `$log
"@
                Set-Content -LiteralPath $guestLog -Value $remote
            } finally {
                Stop-Bridge $h
            }
        } else {
            # The remote host runs in a job (one ssh call for its whole life); a second call reads its ticket.
            $job = Start-Job -ScriptBlock {
                param($root, $Ssh, $script)
                Import-Module (Join-Path $root 'scripts\e2e\TestPc.psm1')
                Invoke-E2eRemote $Ssh $script
            } -ArgumentList $root, $Ssh, @"
$starter
`$log = Join-Path $(& $lit $remoteLogs) 'host.log'
`$p = Start-Bridge $(& $lit $remoteExe) 'host --base 17000' `$log
Start-Sleep -Seconds $($Seconds + 75)
Stop-Bridge `$p
Get-Content -LiteralPath `$log
"@
            try {
                $ticket = (Invoke-E2eRemote $Ssh @"
$starter
Wait-Ticket (Join-Path $(& $lit $remoteLogs) 'host.log') 60
"@) | Select-Object -Last 1
                if ($IdOnly) { $ticket = $ticket -replace '@.*$' }
                Write-Host "  ticket $ticket"
                $g = Start-Bridge $Bridge "join $ticket --base 17100" $guestLog
                Start-Sleep -Seconds $Seconds
                Stop-Bridge $g
            } finally {
                # The host leaves when its sleep ends; wait for its log.
                $remote = Receive-Job $job -Wait -AutoRemoveJob
                Set-Content -LiteralPath $hostLog -Value $remote
            }
        }
        $hostLines = @(Get-Content -LiteralPath $hostLog)
        $guestLines = @(Get-Content -LiteralPath $guestLog)
        foreach ($check in @((Test-DirectPath 'host ' $hostLines), (Test-DirectPath 'guest' $guestLines))) {
            if ($check) { $problems += "$dir $check" }
        }
    }
} finally {
    try { [void](Invoke-E2eRemote $Ssh "Get-Process sfxt-bridge -ErrorAction SilentlyContinue | Where-Object Path -EQ $(& $lit $remoteExe) | Stop-Process -Force") } catch {}
    Exit-E2eLock $Lock
}
Write-Host "logs: $Out"
if ($problems) { throw "no direct LAN path:`n  $($problems -join "`n  ")" }
Write-Host 'direct LAN paths both ways'
