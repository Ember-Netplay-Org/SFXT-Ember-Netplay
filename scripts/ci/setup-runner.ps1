param(
    [Parameter(Mandatory)][string]$Token,                 # a registration token: gh api -X POST repos/<repo>/actions/runners/registration-token --jq .token
    [string]$Repo = 'FRaccie/SFXT-Ember-Netplay',
    [string]$Name = "$env:COMPUTERNAME-sfxt",
    [string]$Root = 'C:\actions-GithubRunners\SFXT-Ember-Netplay',
    [string]$Work = 'C:\w-sfxt',
    [string]$RunnerVersion = '2.338.1',
    [string]$Vcpkg = $env:VCPKG_ROOT
)
# Makes this Windows PC a build machine for the repository's workflows (.github/workflows): a self-hosted GitHub
# Actions runner labelled "sfxt", started at logon in the signed-in desktop session by a scheduled task (as the Ember
# runners on this PC are: a service has no desktop), plus what the build and packaging need beyond Visual Studio 2022
# with C++, Rust and vcpkg: Inno Setup 6 and the GitHub CLI, both per user. Run it as the user the runner runs as;
# again later to update (it replaces the registration). Nothing here needs administrator rights.
#
# Prerequisites it checks: Visual Studio 2022+ with the C++ workload, cargo, vcpkg (VCPKG_ROOT or -Vcpkg).
$ErrorActionPreference = 'Stop'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere) -or -not (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)) {
    throw 'Visual Studio 2022 or newer with the C++ workload is needed'
}
if (-not (Get-Command cargo -ErrorAction SilentlyContinue) -and -not (Test-Path "$env:USERPROFILE\.cargo\bin\cargo.exe")) { throw 'Rust (cargo) is needed: https://rustup.rs' }
if (-not $Vcpkg -or -not (Test-Path "$Vcpkg\scripts\buildsystems\vcpkg.cmake")) { throw 'vcpkg is needed: set VCPKG_ROOT or pass -Vcpkg' }
[Environment]::SetEnvironmentVariable('VCPKG_ROOT', $Vcpkg, 'User')

$tools = "$env:LOCALAPPDATA\sfxt-ci"
New-Item -ItemType Directory -Force $tools | Out-Null

# Inno Setup 6, for the setup.exe (scripts/package.ps1 -Installer looks in LOCALAPPDATA\Programs).
if (-not (Get-ChildItem "${env:ProgramFiles(x86)}\Inno Setup 6", "$env:ProgramFiles\Inno Setup 6", "$env:LOCALAPPDATA\Programs\Inno Setup 6" -Filter ISCC.exe -ErrorAction SilentlyContinue)) {
    Write-Host '== Inno Setup 6'
    $setup = "$tools\innosetup.exe"
    Invoke-WebRequest 'https://github.com/jrsoftware/issrc/releases/download/is-6_7_3/innosetup-6.7.3.exe' -OutFile $setup   # 6.x: installer\sfxt-ember.iss is for Inno Setup 6
    $p = Start-Process $setup -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/CURRENTUSER', "`"/DIR=$env:LOCALAPPDATA\Programs\Inno Setup 6`"" -Wait -PassThru
    if ($p.ExitCode) { throw "Inno Setup install failed ($($p.ExitCode))" }
}

# The GitHub CLI, for publishing the nightly and the releases (the workflows put this folder on PATH).
if (-not (Test-Path "$tools\gh\bin\gh.exe")) {
    Write-Host '== GitHub CLI'
    $asset = (Invoke-RestMethod 'https://api.github.com/repos/cli/cli/releases/latest').assets | Where-Object name -like '*_windows_amd64.zip' | Select-Object -First 1
    Invoke-WebRequest $asset.browser_download_url -OutFile "$tools\gh.zip"
    Expand-Archive "$tools\gh.zip" "$tools\gh-unpacked" -Force
    $bin = Get-ChildItem "$tools\gh-unpacked" -Recurse -Filter gh.exe | Select-Object -First 1
    New-Item -ItemType Directory -Force "$tools\gh" | Out-Null
    Copy-Item (Split-Path $bin.FullName -Parent) "$tools\gh" -Recurse -Force
    Remove-Item "$tools\gh.zip", "$tools\gh-unpacked" -Recurse -Force
}

Write-Host "== runner $Name for $Repo in $Root"
New-Item -ItemType Directory -Force $Root, $Work | Out-Null
if (-not (Test-Path "$Root\config.cmd")) {
    $zip = "$Root\runner.zip"
    Invoke-WebRequest "https://github.com/actions/runner/releases/download/v$RunnerVersion/actions-runner-win-x64-$RunnerVersion.zip" -OutFile $zip
    Expand-Archive $zip $Root -Force
    Remove-Item $zip
}
if (Test-Path "$Root\.runner") {
    # Configured already: a run again only updates the tools and the task. To register anew, first
    # .\config.cmd remove --token <gh api -X POST repos/<repo>/actions/runners/remove-token --jq .token>.
    Write-Host 'runner configured already: kept'
} else {
    Push-Location $Root
    try {
        & .\config.cmd --unattended --replace --url "https://github.com/$Repo" --token $Token --name $Name --labels sfxt --work $Work
        if ($LASTEXITCODE) { throw "runner configuration failed ($LASTEXITCODE)" }
    } finally { Pop-Location }
}
Get-Process Runner.Listener -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$Root\*" } | Stop-Process -Force

$task = "GitHub runner SFXT-Ember-Netplay"
$action = New-ScheduledTaskAction -Execute "$Root\run.cmd" -WorkingDirectory $Root
$trigger = New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME
$principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Limited
$settings = New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Hours 72) -MultipleInstances IgnoreNew -AllowStartIfOnBatteries
Register-ScheduledTask -TaskName $task -Action $action -Trigger $trigger -Principal $principal -Settings $settings -Force | Out-Null
Start-ScheduledTask -TaskName $task
Write-Host "runner registered and started (task '$task'; it starts again at each logon)"
