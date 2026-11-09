#Requires -Version 7.2
<#
.SYNOPSIS
Asks the bridges a game spawned to leave (Ctrl+C), so each prints its I5 STATS line while the game still reads it.

.DESCRIPTION
The sidecar tees its bridge's stdout to <data>\bridge.log (SFXT_BRIDGE_LOG, I11), and the bridge prints STATS only as it
leaves: on stdin closing or Ctrl+C (I5). The harness ends a run by killing the game, and the sidecar's kill-on-close
job then ends the bridge before it can print. So before that the harness runs this: for every sfxt-bridge.exe whose
parent is -GamePid it attaches to the bridge's console (the sidecar starts it with CREATE_NO_WINDOW, which gives it
one), sends CTRL_C_EVENT there, and waits until the bridge has exited and -BridgeLog holds one STATS line more than
before, or -WaitMs.

It runs as its own process: attaching to another console means leaving this one (FreeConsole), so the caller must not
be the harness itself. Run it in the game's session (a console cannot be attached across sessions): the harness runs
it directly on this PC and through a scheduled task on the test PC. Its report goes to stdout and to -Log.

Exit code: 0 every bridge left and the log has the new STATS lines (or there was no bridge), 1 otherwise.
#>
param(
    [Parameter(Mandatory)][int]$GamePid,
    [string]$BridgeLog,                     # <data>\bridge.log: wait for the STATS lines there too
    [int]$WaitMs = 8000,                    # the bridge lets its closes go out first (net.rs finish: about 1-2 s)
    [string]$Log
)
$ErrorActionPreference = 'Stop'

$report = [System.Collections.Generic.List[string]]::new()
function Say([string]$Line) {
    $report.Add($Line)
    if ($Log) { try { Add-Content -LiteralPath $Log -Value $Line } catch { } }
}

function Get-StatsCount {
    if (-not $BridgeLog -or -not (Test-Path -LiteralPath $BridgeLog)) { return 0 }
    # Read shared: the sidecar keeps the file open for appending.
    $share = [System.IO.FileShare]::ReadWrite -bor [System.IO.FileShare]::Delete
    $fs = [System.IO.FileStream]::new($BridgeLog, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, $share)
    try { $text = [System.IO.StreamReader]::new($fs).ReadToEnd() } finally { $fs.Dispose() }
    @([regex]::Matches($text, '(?m)^STATS sent \d+ dropped \d+ delayed_ms_mean')).Count
}

Add-Type -Namespace SfxtE2e -Name Console -MemberDefinition @'
[DllImport("kernel32.dll", SetLastError = true)] static extern bool FreeConsole();
[DllImport("kernel32.dll", SetLastError = true)] static extern bool AttachConsole(uint pid);
[DllImport("kernel32.dll", SetLastError = true)] static extern bool SetConsoleCtrlHandler(System.IntPtr handler, bool add);
[DllImport("kernel32.dll", SetLastError = true)] static extern bool GenerateConsoleCtrlEvent(uint ctrlEvent, uint group);
// CTRL_C_EVENT to every process on pid's console (group 0), with this process set to ignore it. Returns 0, or the
// Win32 error of the step that failed. This process has no console afterwards.
public static int SendCtrlC(uint pid) {
    FreeConsole();
    if (!AttachConsole(pid)) return Marshal.GetLastWin32Error();
    SetConsoleCtrlHandler(System.IntPtr.Zero, true);
    int error = GenerateConsoleCtrlEvent(0, 0) ? 0 : Marshal.GetLastWin32Error();
    FreeConsole();
    return error;
}
'@

$game = Get-Process -Id $GamePid -ErrorAction SilentlyContinue
$bridges = @(if ($game) {
        Get-CimInstance Win32_Process -Filter "Name='sfxt-bridge.exe' AND ParentProcessId=$GamePid" |
            ForEach-Object { Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue } |
            # Started after the game: its child, not a process that took over a parent pid the game left behind.
            Where-Object { $_.StartTime -ge $game.StartTime }
    })
$ok = $true
if (-not $game) { Say "no game with pid $GamePid" }
elseif (-not $bridges) { Say "no bridge under pid $GamePid" }
else {
    $before = Get-StatsCount
    $sent = @()
    foreach ($p in $bridges) {
        $err = [SfxtE2e.Console]::SendCtrlC([uint32]$p.Id)
        if ($err) { Say "bridge $($p.Id): Ctrl+C not sent (Win32 error $err)"; $ok = $false } else { Say "bridge $($p.Id): Ctrl+C sent"; $sent += $p }
    }
    $want = $before + $sent.Count
    $until = [DateTime]::UtcNow.AddMilliseconds($WaitMs)
    while ([DateTime]::UtcNow -lt $until) {
        if (-not @($sent | Where-Object { -not $_.HasExited }) -and (Get-StatsCount) -ge $want) { break }
        Start-Sleep -Milliseconds 100
    }
    foreach ($p in $sent) {
        if ($p.HasExited) { Say "bridge $($p.Id): exited" } else { Say "bridge $($p.Id): still running after $WaitMs ms"; $ok = $false }
    }
    if ($BridgeLog) {
        $after = Get-StatsCount
        Say "bridge.log: $($after - $before) new STATS line(s), $($sent.Count) wanted"
        if ($after -lt $want) { $ok = $false }
    }
}
$code = if ($ok) { 0 } else { 1 }
Say "done exit $code"   # the last line: a caller that polls -Log knows the report is whole
$report
exit $code