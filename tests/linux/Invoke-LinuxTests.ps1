param(
    [switch]$RequireAll   # fail, rather than skip, when Python, Pillow, shellcheck or a Linux shell (WSL) is missing
)
# Tests for the Linux/Steam Deck install (package DECK), no game and no Steam needed:
#   1. tests/linux/test_steam_shortcut.py: the Python scripts compile; the VDF models and every Steam file edit, on
#      the fake Steam tree;
#   2. scripts/brand/build-sfxt-brand.py --check (assets/brand matches its generator; needs Pillow);
#   3. shellcheck on the bash scripts, when shellcheck is on PATH;
#   4. tests/linux/test-install.sh, the installer end to end on the fake Steam tree (Linux, or WSL on Windows).
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$python = (Get-Command python3, python -ErrorAction SilentlyContinue | Select-Object -First 1).Source
# Windows' Store stub (WindowsApps\python.exe) is on PATH without a Python behind it: only a Python that runs counts.
if ($python) { & $python -c 'import sys' 2>$null; if ($LASTEXITCODE) { $python = $null } }
if (-not $python -and $RequireAll) { throw 'python is needed' }
$failed = [System.Collections.Generic.List[string]]::new()
$skipped = [System.Collections.Generic.List[string]]::new()

function Step([string]$Name, [scriptblock]$Body) {
    Write-Host "== $Name"
    & $Body
    if ($LASTEXITCODE) { $failed.Add($Name) }
}
function Skip([string]$Name, [string]$Why) {
    Write-Host "== $Name skipped: $Why"
    $skipped.Add($Name)
}

Push-Location $root
try {
    if (-not $python) {
        Skip 'steam-shortcut unit tests' 'no Python that runs (only the Store stub on PATH)'
        Skip 'brand check' 'no Python that runs'
    } else {
        Step 'steam-shortcut unit tests' { & $python -B -m unittest tests/linux/test_steam_shortcut.py }
        & $python -c 'import PIL' 2>$null
        if ($LASTEXITCODE) { Skip 'brand check' 'Pillow is not installed (pip install pillow)' }
        else { Step 'brand check' { & $python scripts/brand/build-sfxt-brand.py --check } }
    }

    $bashScripts = 'scripts/linux/install-linux.sh', 'tests/linux/test-install.sh', 'tests/linux/deck-check.sh'
    $shellcheck = Get-Command shellcheck -ErrorAction SilentlyContinue
    if ($shellcheck) { Step 'shellcheck' { & $shellcheck.Source -s bash @bashScripts } }
    else { Skip 'shellcheck' 'not on PATH (pip install shellcheck-py)' }

    # Windows runs the bash test in WSL; Git's bash lacks python3 and realpath -m semantics the script relies on.
    if ($IsLinux -or $IsMacOS) {
        Step 'install-linux.sh on the fake Steam tree' { bash tests/linux/test-install.sh }
    } elseif (Get-Command wsl -ErrorAction SilentlyContinue) {
        $linuxRoot = wsl -e wslpath -a ($root.Replace('\', '/'))
        if ($LASTEXITCODE -or -not $linuxRoot) { Skip 'install-linux.sh on the fake Steam tree' 'WSL has no distribution' }
        else { Step 'install-linux.sh on the fake Steam tree' { wsl -e bash -c "cd '$linuxRoot' && bash tests/linux/test-install.sh" } }
    } else {
        Skip 'install-linux.sh on the fake Steam tree' 'no Linux shell (WSL)'
    }
} finally {
    Pop-Location
}

Write-Host ("linux tests: {0} failed, {1} skipped" -f $failed.Count, $skipped.Count)
if ($failed.Count) { Write-Host ('failed: ' + ($failed -join ', ')); exit 1 }
if ($RequireAll -and $skipped.Count) { Write-Host ('skipped: ' + ($skipped -join ', ')); exit 1 }
exit 0
