# Building SFxT Ember on the Linux build PC

The same `scripts/build.ps1` that builds on Windows cross-compiles on a Linux PC under `pwsh`: clang-cl, lld-link,
llvm-lib, llvm-rc and llvm-mt against the Microsoft CRT and Windows SDK that [xwin](https://github.com/Jake-Shadle/xwin)
splats. The toolchain, the vcpkg triplet and the Detours port are the Ember library's (`cmake/cross`,
`vcpkg-overlays`; its own account is `docs/release/LAPTOP_BUILD.md` in the library checkout). The tests run through
Wine. The result is a clang build: valid for compiling and for the unit tests, not for a release.

## What it needs

| Variable | Meaning |
| --- | --- |
| `SF4E_XWIN` | the xwin splat (x86 and x86_64) |
| `SF4E_LLVM_BIN` | LLVM's bin folder (clang-cl, lld-link, llvm-lib, llvm-rc, llvm-mt) |
| `VCPKG_ROOT` | vcpkg (or `-Vcpkg`) |
| `SFXT_EMBER_ROOT` | another Ember library checkout than the submodule `ember/` (or `-EmberRoot`); optional |
| `SFXT_TEST_EMULATOR` | runs a Windows program (Wine) |
| `SCCACHE_DIR`, `SCCACHE_SERVER_PORT` | this tree's own compiler cache and server (or `-NoCompilerCache`) |
| `SFXT_VCPKG_CACHE` | vcpkg's cache, buildtrees and downloads (or `-VcpkgCache`) |

The build tree, the vcpkg cache, the sccache folder and both checkouts must be outside the home folder: the compiler
sees `z:/home/<user>/...` and the binaries would carry the user's name. Give sccache a folder and port of its own: a hit
from another checkout's tree replays that compile's `/showIncludes`, so ninja would track the other checkout's headers.

## Run

```
pwsh -NoProfile -File scripts/build.ps1 -BuildDir <tree> -EmberRoot <library> -Vcpkg <vcpkg> -VcpkgCache <cache>
```

It configures (vcpkg installs `vcpkg.json` into the tree), builds every target and runs `ctest` with the emulator as
`CMAKE_CROSSCOMPILING_EMULATOR`. `-Target <name>...` limits the build, `-SkipTests` leaves the tests out, and
`CMAKE_BUILD_PARALLEL_LEVEL`, `VCPKG_MAX_CONCURRENCY` and `SFXT_TEST_JOBS` set the jobs. Windows test programs find
vcpkg's DLLs through `WINEPATH` (`<tree>/vcpkg_installed/x86-windows-wchar-filenames/bin`). The Python tools' self-tests
(`SfxtTools*`, `tests/tools/tools.cmake`) run with the laptop's own `python3`, not through the emulator; without a
Python 3 they are not registered.
