# Builds Ember's network helper (sf4-net.exe) from the Ember library checkout for SFxT Ember. The helper is Ember's own,
# unchanged, and an x64 program beside the 32-bit sidecar: the sidecar starts it at the main menu (src/ember/EmberHost) and
# talks to it over its named pipe. The library builds it only inside SF4 Ember's own build (its cmake/sf4e_helper.cmake
# names that tree's source folder), so a game outside the library builds it as SFV Ember's scripts/build-helper.ps1 does;
# this is that script's build, without its provenance record.
#   scripts\build-helper.ps1 [-EmberRoot <library checkout>] -BuildDir <folder> [-Jobs 4]
# Output: <BuildDir>\sf4-net.exe, which the package puts beside SfxtSidecar.dll.
#
# Windows: Visual Studio's x64 tools (vcvars64) for the build script's rc.exe and the C compiles. Linux build PC
# (docs/guides/LAPTOP_BUILD.md): the x64 Windows target cross-compiled with the xwin splat (SF4E_XWIN) and LLVM
# (SF4E_LLVM_BIN), through wrappers this script writes into the build tree, with sccache when SCCACHE_DIR and
# SCCACHE_SERVER_PORT name this tree's own cache. No build-machine path ships in the helper: the source, cargo, rustup and
# target folders are remapped to neutral names.
param(
    [string]$EmberRoot = $env:SFXT_EMBER_ROOT,
    [Parameter(Mandatory)][string]$BuildDir,
    [int]$Jobs = 4
)
$ErrorActionPreference = 'Stop'
if (!$EmberRoot) { $EmberRoot = Join-Path (Split-Path $PSScriptRoot -Parent) 'ember' }   # the submodule
$manifest = Join-Path $EmberRoot 'rust/sf4-net/Cargo.toml'
if (!(Test-Path -LiteralPath $manifest)) { throw "no sf4-net crate at $manifest (run git submodule update --init, or name the library with -EmberRoot)" }
$EmberRoot = (Resolve-Path -LiteralPath $EmberRoot).Path
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
New-Item -ItemType Directory -Force $BuildDir | Out-Null

if ($IsWindows) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2]) }
    }
} else {
    $homeDir = [IO.Path]::GetFullPath($HOME).TrimEnd('/')
    foreach ($place in $EmberRoot, $BuildDir) {
        if ("$place/".StartsWith("$homeDir/")) { throw "'$place' is in the home folder, whose name the helper would carry" }
    }
    $x = $env:SF4E_XWIN; $l = $env:SF4E_LLVM_BIN
    foreach ($folder in $x, $l) { if (!$folder -or !(Test-Path -LiteralPath $folder -PathType Container)) { throw 'SF4E_XWIN and SF4E_LLVM_BIN must name the xwin splat and the LLVM tools' } }
    $tools = Join-Path $BuildDir 'cross-bin'
    New-Item -ItemType Directory -Force $tools | Out-Null
    $inc = "/imsvc $x/crt/include /imsvc $x/sdk/include/ucrt /imsvc $x/sdk/include/um /imsvc $x/sdk/include/shared /imsvc $x/sdk/include/winrt"
    $wrappers = [ordered]@{
        'clang-cl-x64' = "exec '$l/clang-cl' --target=x86_64-pc-windows-msvc $inc `"`$@`""
        'lld-link-x64' = "export LIB='$x/crt/lib/x86_64;$x/sdk/lib/ucrt/x86_64;$x/sdk/lib/um/x86_64'`nexec '$l/lld-link' `"`$@`""
        'rc.exe' = "args=(); for a in `"`$@`"; do case `"`${a,,}`" in /nologo|-nologo) ;; *) args+=(`"`$a`") ;; esac; done`nexec '$l/llvm-rc' /I $x/sdk/include/um /I $x/sdk/include/shared /I $x/sdk/include/ucrt /I $x/crt/include `"`${args[@]}`""
        'ml64.exe' = "exec '$l/llvm-ml' -m64 `"`$@`""
    }
    foreach ($name in $wrappers.Keys) { [IO.File]::WriteAllText((Join-Path $tools $name), "#!/usr/bin/env bash`n$($wrappers[$name])`n") }
    & chmod 0755 @($wrappers.Keys | ForEach-Object { Join-Path $tools $_ })
    $env:PATH = "$tools$([IO.Path]::PathSeparator)$env:PATH"
    $env:CARGO_TARGET_X86_64_PC_WINDOWS_MSVC_LINKER = Join-Path $tools 'lld-link-x64'
    $env:CC_x86_64_pc_windows_msvc = Join-Path $tools 'clang-cl-x64'
    $env:CXX_x86_64_pc_windows_msvc = Join-Path $tools 'clang-cl-x64'
    $env:AR_x86_64_pc_windows_msvc = Join-Path $l 'llvm-lib'
    $sccache = (Get-Command sccache -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
    if ($sccache -and $env:SCCACHE_DIR -and $env:SCCACHE_SERVER_PORT) { $env:RUSTC_WRAPPER = $sccache }
    else { Remove-Item Env:\RUSTC_WRAPPER -ErrorAction SilentlyContinue }
}

$env:CARGO_TARGET_DIR = Join-Path $BuildDir 'sf4-net-target'
$userProfile = if ($IsWindows) { $env:USERPROFILE } else { $HOME }
$cargoHome = if ($env:CARGO_HOME) { $env:CARGO_HOME } else { Join-Path $userProfile '.cargo' }
$rustupHome = if ($env:RUSTUP_HOME) { $env:RUSTUP_HOME } else { Join-Path $userProfile '.rustup' }
# Later --remap-path-prefix rules win in rustc, so the broad one (the user profile) comes first.
$remaps = [ordered]@{ '/user' = $userProfile; '/cargo' = $cargoHome; '/rustup' = $rustupHome; '/src' = $EmberRoot; '/target' = $env:CARGO_TARGET_DIR }
$rustFlags = @('-C', 'target-feature=+crt-static')
$trims = @()
foreach ($name in $remaps.Keys) {
    $from = [IO.Path]::GetFullPath($remaps[$name]).TrimEnd([IO.Path]::DirectorySeparatorChar)
    $rustFlags += "--remap-path-prefix=$from=$name"
    $trims += if ($IsWindows) { "/d1trimfile:$from\" } else { "/clang:-ffile-prefix-map=$from=$name" }
}
$env:CARGO_ENCODED_RUSTFLAGS = $rustFlags -join [string][char]0x1f
Remove-Item Env:\RUSTFLAGS -ErrorAction SilentlyContinue
if ($IsWindows) { $env:CFLAGS = $trims -join ' ' } else { $env:CFLAGS_x86_64_pc_windows_msvc = $trims -join ' ' }

cargo build --release --locked --manifest-path $manifest -j $Jobs --target x86_64-pc-windows-msvc
if ($LASTEXITCODE) { throw "cargo build failed ($LASTEXITCODE)" }
$helper = Join-Path $BuildDir 'sf4-net.exe'
Copy-Item (Join-Path $env:CARGO_TARGET_DIR 'x86_64-pc-windows-msvc/release/sf4-net.exe') $helper -Force
Write-Output "built $helper from $EmberRoot at $(git -C $EmberRoot rev-parse --short HEAD)"
