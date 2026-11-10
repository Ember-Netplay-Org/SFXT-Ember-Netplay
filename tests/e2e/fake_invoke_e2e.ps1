#Requires -Version 7.2
# Stands in for scripts/e2e/Invoke-E2e.ps1 in harness_test.ps1's Invoke-E2eMatrix.ps1 case: takes the same parameters,
# writes <OutDir>\fake-<stamp>-<scenario>-<cell>.json with its start and end (UTC ticks) and group, sleeps -Ms, and
# exits 1 the first time it runs testpc-2/hub-1way-100 (a marker file remembers that), else 0.
param(
    [string]$Scenario, [string]$Cell, [string]$Package, [string]$OutDir, [string]$Stamp, [string]$Matrix,
    [string]$Group, [string]$SaveSeed, [hashtable]$ExtraEnv = @{}, [int]$Ms = 1500
)
$start = [DateTime]::UtcNow.Ticks
Write-Host "fake run $Scenario/$Cell group '$Group' stamp $Stamp"
Start-Sleep -Milliseconds $Ms
$code = 0
$marker = Join-Path $OutDir "failed-once-$Scenario-$Cell"
if ("$Scenario/$Cell" -eq 'testpc-2/hub-1way-100' -and -not (Test-Path -LiteralPath $marker)) { Set-Content -LiteralPath $marker 'x'; $code = 1 }
@{ scenario = $Scenario; cell = $Cell; group = $Group; start = $start; end = [DateTime]::UtcNow.Ticks; code = $code; extra = $ExtraEnv['SFXT_X'] } |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutDir "fake-$Stamp-$Scenario-$Cell.json")
exit $code
