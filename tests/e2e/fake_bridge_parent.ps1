#Requires -Version 7.2
# Stands in for the sidecar's bridge spawn in tests/e2e/harness_test.ps1 (no game): starts sfxt-bridge.exe hidden
# (CREATE_NO_WINDOW, as Sidecar.cxx RunBridge does) with its stdin and stdout on pipes, appends every stdout line to
# -BridgeLog (SFXT_BRIDGE_LOG's tee), and keeps the bridge's stdin open until it is killed, as a game does.
param(
    [Parameter(Mandatory)][string]$Bridge,
    [Parameter(Mandatory)][string]$BridgeLog,
    [Parameter(Mandatory)][string]$BridgeArgs   # one string, split on spaces (pwsh -File would take "--x" for a parameter)
)
$ErrorActionPreference = 'Stop'
$psi = [System.Diagnostics.ProcessStartInfo]::new($Bridge)
foreach ($a in $BridgeArgs -split ' +') { $psi.ArgumentList.Add($a) }
$psi.UseShellExecute = $false
$psi.CreateNoWindow = $true
$psi.RedirectStandardInput = $true
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.Environment['SFXT_SHORT_SERVICE'] = 'http://127.0.0.1:9/s/v1/'
$p = [System.Diagnostics.Process]::Start($psi)
$log = [System.IO.StreamWriter]::new([System.IO.FileStream]::new($BridgeLog, [System.IO.FileMode]::Append, [System.IO.FileAccess]::Write, [System.IO.FileShare]::ReadWrite))
$log.AutoFlush = $true
$err = $p.StandardError.ReadToEndAsync()
while ($null -ne ($line = $p.StandardOutput.ReadLine())) { $log.WriteLine($line) }
$p.WaitForExit()
foreach ($e in $err.Result -split "`r?`n" | Where-Object { $_ }) { $log.WriteLine("(stderr) $e") }
$log.WriteLine("(bridge exited $($p.ExitCode))")
# A game keeps running after its bridge left.
while ($true) { Start-Sleep -Seconds 1 }
