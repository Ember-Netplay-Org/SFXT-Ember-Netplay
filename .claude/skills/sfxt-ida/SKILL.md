---
name: sfxt-ida
description: Run IDA Pro 9.1 headless (idat + IDAPython + Hex-Rays) on SFTK.exe databases to decompile functions, list classes and vtables, read struct offsets, find xrefs and port addresses between the Steam and Community builds. Use whenever SFxT code needs a verified game address or layout.
---
# Headless IDA for SFTK.exe

## Databases (never open the shared ones; copy first)
| Build | Shared db | Notes |
|---|---|---|
| Community Fix v1.1 `fc1d9604` (target) | `D:\sfxt-re\tmp\ida-online\fix11.i64` | auto-analysed, no RTTI names |
| Steam unpacked | `D:\sfxt-re\tmp\ida-online\steam.i64` | RTTI names (`XG::SFTK::...::vfN`) |
```powershell
$db = "D:\sfxt-re\tmp\ida-online\<topic>-fix11.i64"
if (-not (Test-Path $db)) { Copy-Item D:\sfxt-re\tmp\ida-online\fix11.i64 $db }
```
If `fix11.i64` is missing, build it once (about 15-30 min):
`idat.exe -B -L"<log>" D:\sfxt-re\tmp\ida-online\fix11.exe` (writes `fix11.i64` beside it).

## Running a script
```powershell
& 'C:\Program Files\IDA Professional 9.1\idat.exe' -A "-S`"$script`" `"$out`"" $db
```
The script gets its arguments in `idc.ARGV` (`ARGV[1]` = first). Template:
```python
import idc, ida_auto, ida_hexrays, ida_funcs, idautils, ida_name, ida_bytes
ida_auto.auto_wait()
out = open(idc.ARGV[1], "w")
for ea in (0x821F40, 0x822710):
    f = ida_funcs.get_func(ea)
    out.write("== %08x %s\n" % (ea, ida_name.get_name(ea)))
    try: out.write(str(ida_hexrays.decompile(f.start_ea)) + "\n")
    except Exception as e: out.write("decompile failed: %s\n" % e)
out.close()
idc.qexit(0)
```
Useful calls: `idautils.XrefsTo(ea)`, `idautils.CodeRefsTo(ea, 0)`, `idautils.Names()`
(RTTI-named vtables `...::vftable`), `ida_bytes.get_bytes(ea, n)`, `idc.get_func_name(ea)`.
A run takes ~10 s plus the work; batch many addresses into one script.

## Porting Steam -> Community
Take a byte window around the Steam function, mask every relocated dword and rel32 branch,
and require exactly one match in the Community `.text` (see `D:\sfxt-re\tools\port_addresses.py`;
known pairs: OnlineMainState 0x827130 -> 0x821F40, stream writer 0x827900 -> 0x822710).
Vtables: match by RTTI class name. Record each ported address with the method used.

## Reporting
Every address: build, how verified, a short Hex-Rays excerpt. Unverified = "guess".
