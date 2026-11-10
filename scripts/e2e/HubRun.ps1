#Requires -Version 7.2
<#
.SYNOPSIS
Runs `sfxt-bridge hub` on the test PC for a run whose games are all there (TestPc.psm1), and stops it so it prints STATS.

.DESCRIPTION
On DEV the harness keeps the hub's stdin itself (Start-E2eHub). On the test PC an ssh session cannot keep a process
(its processes end with it), so a scheduled task starts this under a headless conhost: it starts the hub under cmd.exe
with stdout and stderr to -Log, as Start-E2eHub does, holds its stdin, and when -Stop appears closes it (I5: "close =
leave"), so the hub prints its STATS line, and waits up to -ExitMs for it to exit (then kills it). Its own lines go to
-Log + '.run' ('hub up <pid>', 'hub exited <code>', 'hub killed').
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$ArgumentsFile,   # the words after the exe, quoted as for cmd (an impairment has ; and ,)
    [Parameter(Mandatory)][string]$Log,
    [Parameter(Mandatory)][string]$Stop,
    [int]$ExitMs = 5000,
    [int]$MaxMinutes = 240
)
$ErrorActionPreference = 'Stop'
$runLog = "$Log.run"
function Say([string]$Line) { try { Add-Content -LiteralPath $runLog -Value "$((Get-Date).ToString('HH:mm:ss.fff')) $Line" } catch { } }
$Arguments = (Get-Content -LiteralPath $ArgumentsFile -Raw).Trim()

$psi = [System.Diagnostics.ProcessStartInfo]::new($env:ComSpec, "/d /s /c `"`"$Exe`" $Arguments 1>`"$Log`" 2>&1`"")
$psi.UseShellExecute = $false
$psi.RedirectStandardInput = $true
$psi.CreateNoWindow = $true
$psi.WorkingDirectory = Split-Path $Log
$shell = [System.Diagnostics.Process]::Start($psi)
Say "hub up $($shell.Id)"
$deadline = [DateTime]::UtcNow.AddMinutes($MaxMinutes)
while (-not $shell.HasExited -and -not (Test-Path -LiteralPath $Stop) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 200 }
if ($shell.HasExited) { Say "hub exited $($shell.ExitCode) before the stop"; exit 1 }
try { $shell.StandardInput.Close() } catch { }
if ($shell.WaitForExit($ExitMs)) { Say "hub exited $($shell.ExitCode)"; exit 0 }
# The bridge under cmd.exe first: killing cmd alone would leave it.
Get-CimInstance Win32_Process -Filter "ParentProcessId=$($shell.Id)" | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
$shell.Kill()
Say 'hub killed'
exit 1
