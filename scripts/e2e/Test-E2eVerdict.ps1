#Requires -Version 7.2
<#
.SYNOPSIS
Judges an e2e run folder from its logs (TEST_PLAN §4.3, §5.7) and writes verdict.json.

.DESCRIPTION
A pure function of the run's plan.json, results.json and the instances' sfxt.log, xlive.log, bridge.log plus the
hub's hub.log (Verdict.psm1). Prints one line per check.
Exit code: 0 pass, 1 fail, 2 invalid (the run did not exercise what the cell measures).

.EXAMPLE
scripts\e2e\Test-E2eVerdict.ps1 -Run out\e2e\20261108-120000-two-hub
#>
using module .\Verdict.psm1
param(
    [Parameter(Mandatory)][string]$Run,
    [string]$Out            # default <run>\verdict.json
)
$ErrorActionPreference = 'Stop'
$inputs = Read-E2eRun -Run $Run
$verdict = Get-E2eVerdict -Cell $inputs.cell -Instances $inputs.instances -BridgeStats $inputs.bridgeStats
if (-not $Out) { $Out = Join-Path $Run 'verdict.json' }
[ordered]@{
    passed = $verdict.passed
    status = $verdict.status
    scenario = $inputs.cell.Scenario
    cell = $inputs.cell.Name
    checks = @($verdict.checks | ForEach-Object { [ordered]@{ name = $_.Name; measured = $_.Measured; limit = $_.Limit; ok = $_.Ok; kind = $_.Kind } })
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $Out -Encoding utf8
Format-E2eVerdict -Verdict $verdict | Write-Host
exit $(switch ($verdict.status) { 'pass' { 0 } 'invalid' { 2 } default { 1 } })
