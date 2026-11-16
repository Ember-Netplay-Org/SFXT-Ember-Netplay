param(
    [string]$Vcpkg = $env:VCPKG_ROOT,
    [string]$Config = 'RelWithDebInfo',
    [switch]$Clean,
    [string]$VersionSuffix = '',               # a nightly's -nightly.<date>.<commit>; empty for a release
    [string]$Configure = $env:SFXT_CONFIGURE   # a configure wrapper called as <wrapper> <cmake.exe> <args> (a lab's caches)
)
# Builds the sidecar (SfxtSidecar.dll), the launcher (SfxtLauncher.exe), Ember's xlive.dll and the bridge (sfxt-bridge.exe)
# into out\.
#   scripts\build.ps1 [-Vcpkg <vcpkg root>] [-Config RelWithDebInfo|Debug] [-Clean] [-VersionSuffix -nightly.<date>.<commit>]
# Needs Visual Studio 2022 or newer with the C++ workload, CMake and Ninja (both come with it), vcpkg, and Rust (cargo).
# The CMake project is SF4 Ember Netplay's (the ember submodule), with this checkout added and its vcpkg.json installed.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root 'out'

if (-not (Test-Path "$root\ember\CMakeLists.txt")) {
    git -C $root submodule update --init ember
    if ($LASTEXITCODE) { throw 'the ember submodule did not check out' }
}
if (-not $Vcpkg) {
    foreach ($guess in "$root\..\vcpkg", "$root\..\ember-build\vcpkg", "$env:USERPROFILE\vcpkg") {
        if (Test-Path "$guess\scripts\buildsystems\vcpkg.cmake") { $Vcpkg = (Resolve-Path $guess).Path; break }
    }
}
if (-not $Vcpkg -or -not (Test-Path "$Vcpkg\scripts\buildsystems\vcpkg.cmake")) { throw 'vcpkg not found: pass -Vcpkg or set VCPKG_ROOT' }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio with the C++ tools not found' }
# CMake and Ninja: the newest of the one on PATH and the ones Visual Studio's CMake component ships (an older Visual
# Studio's CMake is too old for Ember).
function Find-Tool([string]$name, [string]$inVs) {
    $found = @((Get-Command $name -ErrorAction SilentlyContinue).Source) + @(& $vswhere -all -products * -property installationPath | ForEach-Object { "$_\$inVs" }) |
        Where-Object { $_ -and (Test-Path $_) } | Sort-Object { [version](@(& $_ --version)[0] -replace '^\D*(\d+\.\d+\.\d+).*', '$1') } -Descending | Select-Object -First 1
    if (-not $found) { throw "$name not found (install the CMake component of Visual Studio, or put $name on PATH)" }
    $found
}
$cmake = Find-Tool cmake 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja = Find-Tool ninja 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$cargo = (Get-Command cargo -ErrorAction SilentlyContinue).Source
if (-not $cargo) { $cargo = "$env:USERPROFILE\.cargo\bin\cargo.exe" }
if (-not (Test-Path $cargo)) { throw 'cargo (Rust) not found' }

if ($Clean -and (Test-Path $build)) { Move-Item $build "$build-old-$(Get-Date -Format yyyyMMddHHmmss)" }   # ignored by git (/out*/)

# The game is 32-bit: the x86 compiler, and Ember's triplet (its vcpkg-overlays) reads this environment. It is loaded
# into this process once: a second vcvarsall on top of the first doubles PATH, INCLUDE and LIB, and vcpkg's own
# vcvarsall in the configure then returns 255 ("configure failed"). That is what happened to the first scripts\test.ps1
# run after scripts\build.ps1 in the same PowerShell, and to build.ps1 after test.ps1; a new shell passed.
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x86' -or "$env:VSINSTALLDIR".TrimEnd('\') -ne $vs.TrimEnd('\')) {
    $environment = & cmd.exe /d /s /c "`"$vs\VC\Auxiliary\Build\vcvarsall.bat`" x86 >nul && set"
    if ($LASTEXITCODE) { throw 'vcvarsall x86 failed' }
    foreach ($line in $environment) { if ($line -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
}

Write-Host "== configure ($Config)"
$configureArgs = @('-S', "$root\ember", '-B', $build, '-G', 'Ninja', "-DCMAKE_MAKE_PROGRAM=$ninja", "-DCMAKE_BUILD_TYPE=$Config",
    "-DCMAKE_TOOLCHAIN_FILE=$Vcpkg\scripts\buildsystems\vcpkg.cmake", '-DVCPKG_TARGET_TRIPLET=x86-windows-wchar-filenames',
    "-DVCPKG_MANIFEST_DIR=$root", "-DSFXT_SOURCE_DIR=$root", "-DSFXT_VERSION_SUFFIX=$VersionSuffix",
    '-DBUILD_TESTING=OFF', '-DSF4E_BUILD_IROH_HELPER=OFF', '-DSF4E_BUILD_DISCORD=OFF')
if ($Configure) { & $Configure $cmake @configureArgs } else { & $cmake @configureArgs }
if ($LASTEXITCODE) { throw 'configure failed' }
Write-Host '== SfxtSidecar.dll, SfxtLauncher.exe, xlive.dll and SfxtPatch.exe'
& $cmake --build $build --target SfxtSidecar SfxtLauncher xlive SfxtPatch
if ($LASTEXITCODE) { throw 'build failed' }
Write-Host '== sfxt-bridge.exe'
# The paths Rust puts in the exe (each crate's source, for its panic messages) start at ~ and the checkout, not at
# C:\Users\<user>\...
$rustFlags = $env:RUSTFLAGS
$env:RUSTFLAGS = "--remap-path-prefix=$env:USERPROFILE=~ --remap-path-prefix=$root=."
try {
    & $cargo build --release --manifest-path "$root\rust\sfxt-bridge\Cargo.toml" --target-dir "$build\bridge"
    if ($LASTEXITCODE) { throw 'cargo build failed' }
} finally {
    $env:RUSTFLAGS = $rustFlags
}
# The sidecar spawns sfxt-bridge.exe from beside itself (the shipped zip lays them side by side). Copy it into
# out\sfxt\ so a DEV launch from the build tree matches that layout; otherwise a room create reports "bridge not found".
Copy-Item "$build\bridge\release\sfxt-bridge.exe" "$build\sfxt\sfxt-bridge.exe" -Force
Write-Host "built $build\sfxt\SfxtSidecar.dll"
Write-Host "built $build\sfxt\SfxtLauncher.exe"
Write-Host "built $build\sfxt\xlive.dll"
Write-Host "built $build\bridge\release\sfxt-bridge.exe (copied to $build\sfxt\sfxt-bridge.exe)"
