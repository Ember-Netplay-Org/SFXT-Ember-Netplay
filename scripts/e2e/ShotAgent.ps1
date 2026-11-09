#Requires -Version 7.2
<#
.SYNOPSIS
Takes the game pictures of one test PC instance, in the console session, the moment a flow's `shot` step asks.

.DESCRIPTION
TestPc.psm1 starts this once per remote instance, before its game, through a scheduled task with an Interactive
principal (the desktop's session: ssh has none, and PrintWindow, duplication and the screen read only their own
session's desktop), under `conhost.exe --headless`, so no console window ever opens over the game. A focus change
can minimise the fullscreen game, which is why each shot no longer starts its own task and process.

A request is <Queue>\<id>.req, JSON { "pid": <game pid>, "path": "<png>" }, written whole and renamed into place. The
agent saves the picture (Save-GameShot -NoFocus) and answers <Queue>\<id>.done with how it was taken ('print',
'duplicate', 'screen', with '-blank' when all black), 'none', or 'error <message>'. A request with "rect": [x, y, w,
h] in place of "path" moves the game's window there instead (several games tiled on one desktop) and answers
'tiled <x>,<y>,<w>,<h>', or 'none' while the game has no window. It writes <Queue>\agent.pid when
ready, logs to -Log (default <Queue>\agent.log; TestPc.psm1 passes <data>\shot-agent.log, which comes back with the
run's data), and exits when <Queue>\stop appears, the queue folder goes, or after MaxMinutes.
#>
param(
    [Parameter(Mandatory)][string]$Queue,
    [string]$Log = (Join-Path $Queue 'agent.log'),
    [int]$MaxMinutes = 240
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'GameWindow.psm1')
New-Item -ItemType Directory -Force $Queue, (Split-Path $Log) | Out-Null
function Write-AgentLog([string]$Line) {
    try { Add-Content -LiteralPath $Log -Value "$((Get-Date).ToString('HH:mm:ss.fff')) $Line" } catch { }   # the run folder may be gone
}
function Write-Whole([string]$Path, [string]$Text) {
    [IO.File]::WriteAllText("$Path.tmp", $Text); [IO.File]::Move("$Path.tmp", $Path, $true)
}

# Physical pixels for both the window frame and DXGI's desktop coordinates (and DuplicateOutput on a scaled monitor).
$dpi = [Sfxt.E2e.ScreenDuplication]::UsePerMonitorDpi()
Write-AgentLog "agent $PID up: session $((Get-Process -Id $PID).SessionId), per-monitor DPI $dpi"
Write-Whole (Join-Path $Queue 'agent.pid') "$PID"
$deadline = [DateTime]::UtcNow.AddMinutes($MaxMinutes)
while ([DateTime]::UtcNow -lt $deadline -and (Test-Path -LiteralPath $Queue) -and -not (Test-Path -LiteralPath (Join-Path $Queue 'stop'))) {
    foreach ($req in @(Get-ChildItem -LiteralPath $Queue -Filter '*.req' -ErrorAction SilentlyContinue)) {
        $id = $req.BaseName
        $answer = try {
            $q = Get-Content -LiteralPath $req.FullName -Raw | ConvertFrom-Json
            if ($q.PSObject.Properties['rect']) {
                # A tile request (several games on one desktop): the window moved to its place, 'none' while it has none.
                $hwnd = Get-GameWindow -ProcessId $q.pid
                if ($hwnd -eq [IntPtr]::Zero) { 'none' }
                else {
                    $x, $y, $w, $h = @($q.rect | ForEach-Object { [int]$_ })
                    if ([Sfxt.E2e.GameWindow]::MoveWindow($hwnd, $x, $y, $w, $h, $true)) { "tiled $x,$y,$w,$h" } else { 'error MoveWindow failed' }
                }
            } else {
                $verbose = [System.Collections.Generic.List[string]]::new()
                $how = Save-GameShot -ProcessId $q.pid -Path $q.path -NoFocus -Verbose 4>&1 | ForEach-Object {
                    if ($_ -is [System.Management.Automation.VerboseRecord]) { $verbose.Add($_.Message) } else { $_ }
                }
                foreach ($v in $verbose) { Write-AgentLog "$id $v" }
                if ($how) { "$how" } else { 'none' }
            }
        } catch {
            "error $($_.Exception.Message)"
        }
        Write-AgentLog "$id -> $answer"
        Remove-Item -LiteralPath $req.FullName -Force -ErrorAction SilentlyContinue
        try { Write-Whole (Join-Path $Queue "$id.done") $answer } catch { Write-AgentLog "$id answer: $($_.Exception.Message)" }
    }
    Start-Sleep -Milliseconds 100
}
Write-AgentLog "agent $PID exits"
