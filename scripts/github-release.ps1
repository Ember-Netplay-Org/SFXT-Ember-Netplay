param(
    [string]$Notes = '',       # extra release notes (markdown)
    [switch]$Draft,
    [string]$Repo = ''         # owner/name: publish there (the public downloads repository) instead of this one
)
# Publishes dist\ (scripts\package.ps1 -Installer) as a GitHub prerelease v<version>: the zip, the installer,
# SHA256SUMS, the Linux installer's two scripts and the Deck's double-click installer (docs\guides\LINUX.md has players
# download them). The symbols zip stays local (for crash reports), it is not attached. With -Repo the release goes to
# that repository, which has none of this one's commits: its tag is made on its own default branch.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
# The built version (with a nightly's suffix), else the project's.
$versionFile = "$root\out\sfxt\generated\version.txt"
$version = if (Test-Path $versionFile) { (Get-Content $versionFile -Raw).Trim() } else { (Select-String -Path "$root\CMakeLists.txt" -Pattern 'set\(SFXT_VERSION "([0-9.]+)"').Matches[0].Groups[1].Value }
$name = "sfxt-ember-$version"
# A beta is "Beta <n>" (SFXT_PRERELEASE beta.<n>, one up per bugfix release until 1.0.0 is stable); anything else a test build.
$what = if ($version -match '^\d+\.\d+\.\d+-beta\.(\d+)$') { "Beta $($Matches[1]) ($version)" } else { "Test build $version" }
$title = if ($what -like 'Beta *') { "SFxT Ember $what" } else { $what }
# The version's release notes (docs\release\<version>.md), when there are any, go first.
$notesFile = "$root\docs\release\$version.md"
if (-not $Notes -and (Test-Path $notesFile)) { $Notes = Get-Content $notesFile -Raw }
$files = "$root\dist\$name.zip", "$root\dist\$name-setup.exe", "$root\dist\$name-SHA256SUMS.txt",
    "$root\scripts\linux\install-linux.sh", "$root\scripts\linux\steam-shortcut.py", "$root\scripts\linux\install-sfxt-ember.desktop"
foreach ($f in $files) { if (-not (Test-Path $f)) { throw "missing ${f}: run scripts\package.ps1 -Installer" } }
if (git -C $root status --porcelain) { throw 'uncommitted changes: commit before releasing' }

$body = @"
$what of SFxT Ember Netplay. It can crash or desync; crash reports are sent automatically
(an empty sfxt-ember-no-reports.txt in %APPDATA%\sfxt turns them off).

Install: run the setup, or extract the zip into a folder of your own (not the game's) and start
sfxt-ember-launcher.exe. See README.txt.

Linux and Steam Deck: download install-linux.sh and steam-shortcut.py into one folder and run
"bash install-linux.sh", or on a Deck double-click install-sfxt-ember.desktop (Desktop Mode). See linux\LINUX.md
in the zip.

$Notes
"@
$ghArgs = @("v$version") + $files + @('--title', $title, '--notes', $body, '--prerelease')
if ($Repo) { $ghArgs += @('--repo', $Repo) } else { $ghArgs += @('--target', (git -C $root rev-parse HEAD)) }
if ($Draft) { $ghArgs += '--draft' }
gh release create @ghArgs
if ($LASTEXITCODE) { throw 'gh release create failed' }
