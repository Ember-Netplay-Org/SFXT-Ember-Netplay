param(
    [string]$Deps,                                   # a vcpkg x86 install with nlohmann/json and detours (include\, lib\)
    [string]$Out = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'out-patch'),
    [switch]$NoRun
)
# Builds the Ember SFxT Patch core on its own (no Ember checkout needed) with the x86 MSVC compiler:
# out-patch\SfxtPatch.exe and out-patch\SfxtPatchTest.exe, then runs the unit tests.
#   scripts\patch\Test-EmberPatchNative.ps1 [-Deps <vcpkg_installed\x86-windows-wchar-filenames>]
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
if (-not $Deps) {
    foreach ($guess in "$root\out\vcpkg_installed\x86-windows-wchar-filenames", "$root\..\..\..\out\vcpkg_installed\x86-windows-wchar-filenames",
        "$root\..\out\vcpkg_installed\x86-windows-wchar-filenames", "$root\..\deps-nightly\x86-windows-wchar-filenames", "$root\..\..\..\..\deps-nightly\x86-windows-wchar-filenames") {
        if (Test-Path "$guess\include\nlohmann\json.hpp") { $Deps = (Resolve-Path $guess).Path; break }
    }
}
if (-not $Deps -or -not (Test-Path "$Deps\include\nlohmann\json.hpp")) { throw 'nlohmann/json and detours (x86) not found: pass -Deps <vcpkg x86 install>' }

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
# Loaded once per shell, as in scripts\build.ps1: a second vcvarsall doubles PATH, INCLUDE and LIB, and a later
# build.ps1 in the same shell inherits that and its vcpkg configure fails with 255.
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x86' -or "$env:VSINSTALLDIR".TrimEnd('\') -ne $vs.TrimEnd('\')) {
    $environment = & cmd.exe /d /s /c "`"$vs\VC\Auxiliary\Build\vcvarsall.bat`" x86 >nul && set"
    if ($LASTEXITCODE) { throw 'vcvarsall x86 failed' }
    foreach ($line in $environment) { if ($line -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
}

New-Item -ItemType Directory -Force $Out | Out-Null
$src = "$root\src\sfxt\patch"
$common = @('/nologo', '/std:c++17', '/EHsc', '/W4', '/WX', '/O2', '/MT', '/utf-8', '/DUNICODE', '/D_UNICODE', '/DNOMINMAX', "/I$Deps\include", "/Fo$Out\")
# "Patch" in an exe name makes Windows ask for elevation (installer detection) unless it says asInvoker.
$uac = @('/MANIFEST:EMBED', "/MANIFESTUAC:level='asInvoker' uiAccess='false'")
$detours = Get-ChildItem "$Deps\lib" -Filter detours.lib | Select-Object -First 1
& cl.exe @common "$src\Patch.cxx" "$src\PatchTool.cxx" "/Fe$Out\SfxtPatch.exe" /link bcrypt.lib @uac
if ($LASTEXITCODE) { throw 'SfxtPatch.exe did not build' }
& cl.exe @common "$src\Patch.cxx" "$src\Redirect.cxx" "$src\test\PatchTest.cxx" "/Fe$Out\SfxtPatchTest.exe" /link bcrypt.lib $detours.FullName @uac
if ($LASTEXITCODE) { throw 'SfxtPatchTest.exe did not build' }
if (-not $NoRun) {
    & "$Out\SfxtPatchTest.exe"
    if ($LASTEXITCODE) { throw 'unit tests failed' }
}
