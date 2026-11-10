# The game windows of an e2e run, by process id: find, tile, photograph, type into. It takes over
# D:\sfxt-re\tools\game-drive.ps1 (which always used the first SFTK process) for N instances. TEST_PLAN §5.8.
#
# Pictures use PrintWindow(PW_RENDERFULLCONTENT), which also captures windows behind others, so four instances need
# no focus changes; it reads the windowed game on DEV (TEST_PLAN §5.8, U15). It does not read the test PC's fullscreen
# D3D9 game (all black, run 20261109-0256-m1-2pc-run2): a black picture falls back to DXGI desktop duplication of the
# window's part of the monitor when the game is in front, then to copying the screen.
Set-StrictMode -Version 3.0
Add-Type -AssemblyName System.Drawing

# Only Win32 in C#: the pictures are made in PowerShell, so the type needs no System.Drawing reference (whose assembly
# split differs between PowerShell versions).
if (-not ('Sfxt.E2e.GameWindow' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
namespace Sfxt.E2e {
public static class GameWindow {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct KEYBDINPUT { public ushort Vk, Scan; public uint Flags, Time; public IntPtr Extra; }
    // INPUT is a union sized by MOUSEINPUT: two more DWORDs than KEYBDINPUT (28 bytes on x86, 40 on x64).
    [StructLayout(LayoutKind.Sequential)] struct INPUT { public uint Type; public KEYBDINPUT Ki; public uint Pad0, Pad1; }
    delegate bool EnumWindowsProc(IntPtr hwnd, IntPtr lParam);

    [DllImport("user32.dll")] static extern bool EnumWindows(EnumWindowsProc proc, IntPtr lParam);
    [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr hwnd, out int pid);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern IntPtr GetWindow(IntPtr hwnd, uint cmd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hwnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr hwnd, int x, int y, int w, int h, bool repaint);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hwnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hwnd, int cmd);
    [DllImport("user32.dll", SetLastError = true)] static extern uint SendInput(uint n, INPUT[] inputs, int size);

    const uint GW_OWNER = 4;

    // The process's visible top-level window that has no owner (the game's own, not a dialog it owns).
    // Process.MainWindowHandle is not used: it is cached per Process object and is 0 while the window is hidden.
    public static IntPtr Find(int pid) {
        IntPtr found = IntPtr.Zero;
        EnumWindows((h, _) => {
            int owner;
            GetWindowThreadProcessId(h, out owner);
            if (owner != pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER) != IntPtr.Zero) return true;
            found = h;
            return false;
        }, IntPtr.Zero);
        return found;
    }

    // DirectInput reads scancodes, not virtual keys (KEYEVENTF_SCANCODE = 8, EXTENDEDKEY = 1, KEYUP = 2).
    // Returns 0, or the Win32 error of SendInput.
    public static int Key(ushort scan, bool extended, bool up) {
        var i = new INPUT { Type = 1 };
        i.Ki.Scan = scan;
        i.Ki.Flags = 8u | (extended ? 1u : 0u) | (up ? 2u : 0u);
        return SendInput(1, new[] { i }, Marshal.SizeOf(typeof(INPUT))) == 1 ? 0 : Marshal.GetLastWin32Error();
    }
}
}
"@
}

# DXGI desktop duplication: what the monitor shows, read from the GPU. It sees a D3D9 game PrintWindow cannot read
# (fullscreen, or a flip-model window DWM does not compose), but only from the desktop's own session and only what is on
# top. COM by vtable slot (Windows SDK 10.0.26100 dxgi.h, dxgi1_2.h, d3d11.h), so no unsafe code and no extra assembly.
if (-not ('Sfxt.E2e.ScreenDuplication' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
namespace Sfxt.E2e {
public static class ScreenDuplication {
    [StructLayout(LayoutKind.Sequential)] struct Tex2D {
        public uint Width, Height, MipLevels, ArraySize, Format, SampleCount, SampleQuality, Usage, BindFlags, CpuAccess, Misc;
    }
    [StructLayout(LayoutKind.Sequential)] struct Mapped { public IntPtr Data; public uint RowPitch, DepthPitch; }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }

    [DllImport("dxgi.dll")] static extern int CreateDXGIFactory1(ref Guid iid, out IntPtr factory);
    [DllImport("d3d11.dll")] static extern int D3D11CreateDevice(IntPtr adapter, int driverType, IntPtr software, uint flags,
        IntPtr levels, uint levelCount, uint sdkVersion, out IntPtr device, out int level, out IntPtr context);
    [DllImport("user32.dll")] static extern IntPtr SetProcessDpiAwarenessContext(IntPtr context);
    [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr hwnd, int attribute, out RECT value, int size);

    delegate uint ReleaseFn(IntPtr self);
    delegate int QueryInterfaceFn(IntPtr self, ref Guid iid, out IntPtr obj);
    delegate int EnumFn(IntPtr self, uint index, out IntPtr obj);
    delegate int GetDescFn(IntPtr self, IntPtr desc);
    delegate int DuplicateOutputFn(IntPtr self, IntPtr device, out IntPtr duplication);
    delegate int AcquireNextFrameFn(IntPtr self, uint timeoutMs, IntPtr frameInfo, out IntPtr resource);
    delegate int ReleaseFrameFn(IntPtr self);
    delegate void TexGetDescFn(IntPtr self, out Tex2D desc);
    delegate int CreateTexture2DFn(IntPtr self, ref Tex2D desc, IntPtr initial, out IntPtr texture);
    delegate void CopyResourceFn(IntPtr self, IntPtr dst, IntPtr src);
    delegate int MapFn(IntPtr self, IntPtr resource, uint subresource, int mapType, uint flags, out Mapped mapped);
    delegate void UnmapFn(IntPtr self, IntPtr resource, uint subresource);

    // Slots: IUnknown 0-2, IDXGIObject 3-6; IDXGIFactory1.EnumAdapters1 12, IDXGIAdapter.EnumOutputs 7,
    // IDXGIOutput.GetDesc 7, IDXGIOutput1.DuplicateOutput 22; IDXGIOutputDuplication AcquireNextFrame 8, ReleaseFrame 14;
    // ID3D11Device.CreateTexture2D 5; ID3D11Texture2D.GetDesc 10; ID3D11DeviceContext Map 14, Unmap 15, CopyResource 47.
    static T Slot<T>(IntPtr obj, int slot) where T : class {
        return (T)(object)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(Marshal.ReadIntPtr(obj), slot * IntPtr.Size), typeof(T));
    }
    static void Release(IntPtr obj) { if (obj != IntPtr.Zero) Slot<ReleaseFn>(obj, 2)(obj); }
    static void Check(int hr, string what) { if (hr < 0) throw new InvalidOperationException(what + " failed: 0x" + hr.ToString("X8")); }

    static Guid IID_IDXGIFactory1 = new Guid("770aae78-f26f-4dba-a829-253c83d1b387");
    static Guid IID_IDXGIOutput1 = new Guid("00cddea8-939b-4b83-a340-a685226666cc");
    static Guid IID_ID3D11Texture2D = new Guid("6f15aaf2-d208-4e89-9ab4-489535d34f9c");
    const int DXGI_ERROR_NOT_FOUND = unchecked((int)0x887A0002);
    const int DXGI_ERROR_WAIT_TIMEOUT = unchecked((int)0x887A0027);
    const uint FORMAT_B8G8R8A8_UNORM = 87, FORMAT_B8G8R8A8_UNORM_SRGB = 91;

    // Per-monitor DPI awareness, so window rectangles and DXGI's desktop coordinates are both physical pixels (and a
    // process that is not aware gets DXGI_ERROR_UNSUPPORTED from DuplicateOutput on a scaled monitor). False when the
    // process already has an awareness (then it is the one it was started with).
    public static bool UsePerMonitorDpi() { return SetProcessDpiAwarenessContext(new IntPtr(-4)) != IntPtr.Zero; }

    // The window's visible frame in physical pixels (DWMWA_EXTENDED_FRAME_BOUNDS), whatever the caller's DPI awareness.
    public static bool FrameBounds(IntPtr hwnd, out RECT r) {
        return DwmGetWindowAttribute(hwnd, 9, out r, Marshal.SizeOf(typeof(RECT))) == 0 && r.Right > r.Left && r.Bottom > r.Top;
    }

    // The pixels of a desktop rectangle (BGRX, rows of width*4 bytes), from the output that holds its centre and
    // clipped to it. Throws with the failing call and HRESULT; a caller that must not fail catches it.
    public static byte[] Capture(int left, int top, int right, int bottom, out int width, out int height) {
        int cx = left + (right - left) / 2, cy = top + (bottom - top) / 2;
        IntPtr factory = IntPtr.Zero, adapter = IntPtr.Zero, output = IntPtr.Zero, output1 = IntPtr.Zero, device = IntPtr.Zero;
        IntPtr context = IntPtr.Zero, duplication = IntPtr.Zero, resource = IntPtr.Zero, texture = IntPtr.Zero, staging = IntPtr.Zero;
        IntPtr desc = Marshal.AllocHGlobal(256), frameInfo = Marshal.AllocHGlobal(256);
        bool frameHeld = false;
        try {
            Check(CreateDXGIFactory1(ref IID_IDXGIFactory1, out factory), "CreateDXGIFactory1");
            RECT screen = new RECT();
            for (uint a = 0; output == IntPtr.Zero; a++) {
                int hr = Slot<EnumFn>(factory, 12)(factory, a, out adapter);
                if (hr == DXGI_ERROR_NOT_FOUND) throw new InvalidOperationException("no monitor shows the point " + cx + "," + cy);
                Check(hr, "EnumAdapters1");
                for (uint o = 0; ; o++) {
                    IntPtr candidate;
                    hr = Slot<EnumFn>(adapter, 7)(adapter, o, out candidate);
                    if (hr == DXGI_ERROR_NOT_FOUND) break;
                    Check(hr, "EnumOutputs");
                    Check(Slot<GetDescFn>(candidate, 7)(candidate, desc), "IDXGIOutput.GetDesc");
                    // DXGI_OUTPUT_DESC: WCHAR DeviceName[32], RECT DesktopCoordinates, BOOL AttachedToDesktop, rotation.
                    RECT d = (RECT)Marshal.PtrToStructure(desc + 64, typeof(RECT));
                    bool attached = Marshal.ReadInt32(desc, 80) != 0;
                    int rotation = Marshal.ReadInt32(desc, 84);
                    if (attached && cx >= d.Left && cx < d.Right && cy >= d.Top && cy < d.Bottom) {
                        if (rotation > 1) { Release(candidate); throw new InvalidOperationException("the monitor is rotated (" + rotation + ")"); }
                        output = candidate; screen = d; break;
                    }
                    Release(candidate);
                }
                if (output == IntPtr.Zero) { Release(adapter); adapter = IntPtr.Zero; }
            }
            int level;
            Check(D3D11CreateDevice(adapter, 0, IntPtr.Zero, 0, IntPtr.Zero, 0, 7, out device, out level, out context), "D3D11CreateDevice");
            Check(Slot<QueryInterfaceFn>(output, 0)(output, ref IID_IDXGIOutput1, out output1), "QueryInterface(IDXGIOutput1)");
            Check(Slot<DuplicateOutputFn>(output1, 22)(output1, device, out duplication), "DuplicateOutput");
            // A new duplication's first frame can be an empty surface (LastPresentTime 0, all black): wait for one the
            // desktop presented, which a running game does every refresh. A desktop that presents nothing in 2 s fails.
            var clock = System.Diagnostics.Stopwatch.StartNew();
            while (true) {
                int got = Slot<AcquireNextFrameFn>(duplication, 8)(duplication, 250, frameInfo, out resource);
                if (got == DXGI_ERROR_WAIT_TIMEOUT) {
                    resource = IntPtr.Zero;
                    if (clock.ElapsedMilliseconds < 2000) continue;
                    throw new InvalidOperationException("AcquireNextFrame: nothing presented in " + clock.ElapsedMilliseconds + " ms");
                }
                Check(got, "AcquireNextFrame");
                frameHeld = true;
                // DXGI_OUTDUPL_FRAME_INFO: LARGE_INTEGER LastPresentTime first.
                if (Marshal.ReadInt64(frameInfo, 0) != 0) break;
                Release(resource); resource = IntPtr.Zero;
                Slot<ReleaseFrameFn>(duplication, 14)(duplication);
                frameHeld = false;
            }
            Check(Slot<QueryInterfaceFn>(resource, 0)(resource, ref IID_ID3D11Texture2D, out texture), "QueryInterface(ID3D11Texture2D)");
            Tex2D td;
            Slot<TexGetDescFn>(texture, 10)(texture, out td);
            if (td.Format != FORMAT_B8G8R8A8_UNORM && td.Format != FORMAT_B8G8R8A8_UNORM_SRGB) throw new InvalidOperationException("desktop format " + td.Format);
            Tex2D sd = td;
            sd.MipLevels = 1; sd.ArraySize = 1; sd.SampleCount = 1; sd.SampleQuality = 0;
            sd.Usage = 3; sd.BindFlags = 0; sd.CpuAccess = 0x20000; sd.Misc = 0;   // STAGING, CPU_ACCESS_READ
            Check(Slot<CreateTexture2DFn>(device, 5)(device, ref sd, IntPtr.Zero, out staging), "CreateTexture2D");
            Slot<CopyResourceFn>(context, 47)(context, staging, texture);
            Slot<ReleaseFrameFn>(duplication, 14)(duplication);
            frameHeld = false;
            // The rectangle in the output's own pixels, clipped to it.
            int x0 = Math.Max(left, screen.Left) - screen.Left, y0 = Math.Max(top, screen.Top) - screen.Top;
            int x1 = Math.Min(right, screen.Right) - screen.Left, y1 = Math.Min(bottom, screen.Bottom) - screen.Top;
            x1 = Math.Min(x1, (int)td.Width); y1 = Math.Min(y1, (int)td.Height);
            width = x1 - x0; height = y1 - y0;
            if (width <= 0 || height <= 0) throw new InvalidOperationException("the window is off its monitor");
            Mapped m;
            Check(Slot<MapFn>(context, 14)(context, staging, 0, 1, 0, out m), "Map");
            byte[] pixels = new byte[width * height * 4];
            try {
                for (int y = 0; y < height; y++) Marshal.Copy(m.Data + (y0 + y) * (int)m.RowPitch + x0 * 4, pixels, y * width * 4, width * 4);
            } finally { Slot<UnmapFn>(context, 15)(context, staging, 0); }
            return pixels;
        } finally {
            if (frameHeld) Slot<ReleaseFrameFn>(duplication, 14)(duplication);
            Release(staging); Release(texture); Release(resource); Release(duplication); Release(context); Release(device);
            Release(output1); Release(output); Release(adapter); Release(factory);
            Marshal.FreeHGlobal(desc); Marshal.FreeHGlobal(frameInfo);
        }
    }
}
}
"@
}

# Windows 8.1+: PrintWindow asks DWM for the composed content instead of sending WM_PRINT.
$script:PW_RENDERFULLCONTENT = 2

function Get-WindowBounds([IntPtr]$hwnd) {
    $r = [Sfxt.E2e.GameWindow+RECT]::new()
    if (-not [Sfxt.E2e.GameWindow]::GetWindowRect($hwnd, [ref]$r) -or $r.Right -le $r.Left -or $r.Bottom -le $r.Top) { return $null }
    return $r
}

function New-PrintedBitmap([IntPtr]$hwnd) {
    $r = Get-WindowBounds $hwnd
    if (-not $r) { return $null }
    $bmp = [System.Drawing.Bitmap]::new($r.Right - $r.Left, $r.Bottom - $r.Top)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    try {
        $hdc = $g.GetHdc()
        $ok = [Sfxt.E2e.GameWindow]::PrintWindow($hwnd, $hdc, $script:PW_RENDERFULLCONTENT)
        $g.ReleaseHdc($hdc)
    } finally { $g.Dispose() }
    if ($ok) { return $bmp }
    $bmp.Dispose()
    return $null
}

function New-ScreenBitmap([IntPtr]$hwnd) {
    $r = Get-WindowBounds $hwnd
    if (-not $r) { return $null }
    $bmp = [System.Drawing.Bitmap]::new($r.Right - $r.Left, $r.Bottom - $r.Top)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    try { $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size) } finally { $g.Dispose() }
    return $bmp
}

# The window's part of the monitor, from DXGI desktop duplication; $null when it cannot be read (the reason is written
# to the verbose stream).
function New-DuplicatedBitmap([IntPtr]$hwnd) {
    $r = [Sfxt.E2e.ScreenDuplication+RECT]::new()
    if (-not [Sfxt.E2e.ScreenDuplication]::FrameBounds($hwnd, [ref]$r)) { return $null }
    $w = 0; $h = 0
    try { $pixels = [Sfxt.E2e.ScreenDuplication]::Capture($r.Left, $r.Top, $r.Right, $r.Bottom, [ref]$w, [ref]$h) }
    catch { Write-Verbose "duplication: $($_.Exception.InnerException.Message ?? $_.Exception.Message)"; return $null }
    $format = [System.Drawing.Imaging.PixelFormat]::Format32bppRgb
    $bmp = [System.Drawing.Bitmap]::new($w, $h, $format)
    $data = $bmp.LockBits([System.Drawing.Rectangle]::new(0, 0, $w, $h), [System.Drawing.Imaging.ImageLockMode]::WriteOnly, $format)
    try {
        # 32 bpp rows are never padded, but the stride is the bitmap's to choose.
        for ($y = 0; $y -lt $h; $y++) { [Runtime.InteropServices.Marshal]::Copy($pixels, $y * $w * 4, [IntPtr]::Add($data.Scan0, $y * $data.Stride), $w * 4) }
    } finally { $bmp.UnlockBits($data) }
    return $bmp
}

function Test-ForegroundWindow([IntPtr]$hwnd) { [Sfxt.E2e.GameWindow]::GetForegroundWindow() -eq $hwnd }

# A D3D window PrintWindow cannot read comes back black: a 16x16 sample grid tells, without reading every pixel.
function Test-BlankBitmap([System.Drawing.Bitmap]$bmp) {
    for ($y = 0; $y -lt 16; $y++) {
        for ($x = 0; $x -lt 16; $x++) {
            $c = $bmp.GetPixel([int]($bmp.Width * ($x + 0.5) / 16), [int]($bmp.Height * ($y + 0.5) / 16))
            if ($c.R -gt 8 -or $c.G -gt 8 -or $c.B -gt 8) { return $false }
        }
    }
    return $true
}

function Send-ScanKey([int]$scan, [bool]$extended, [bool]$up) {
    $err = [Sfxt.E2e.GameWindow]::Key([uint16]$scan, $extended, $up)
    if ($err) { throw [System.ComponentModel.Win32Exception]::new($err) }
}
$script:Scancodes = @{ Enter = 0x1C; Esc = 0x01; Space = 0x39; Up = 0x48; Down = 0x50; Left = 0x4B; Right = 0x4D
    Z = 0x2C; X = 0x2D; C = 0x2E; A = 0x1E; S = 0x1F; D = 0x20; Q = 0x10; W = 0x11; E = 0x12; F9 = 0x43; F10 = 0x44; Back = 0x0E
}
$script:ExtendedKeys = 'Up', 'Down', 'Left', 'Right'
$script:SW_RESTORE = 9
$script:AltScancode = 0x38

function Get-GameWindow {
    <# The game window of a process, or [IntPtr]::Zero while it has none. #>
    param([Parameter(Mandatory)][int]$ProcessId)
    [Sfxt.E2e.GameWindow]::Find($ProcessId)
}

function Wait-GameWindow {
    <# Waits until the process shows its window. Returns the handle, or [IntPtr]::Zero after the timeout. #>
    param([Parameter(Mandatory)][int]$ProcessId, [int]$TimeoutSeconds = 60)
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    do {
        $h = [Sfxt.E2e.GameWindow]::Find($ProcessId)
        if ($h -ne [IntPtr]::Zero) { return $h }
        Start-Sleep -Milliseconds 250
    } while ([DateTime]::UtcNow -lt $deadline)
    [IntPtr]::Zero
}

function Set-GameWindowFront([IntPtr]$hwnd) {
    # Windows only lets a process take the foreground right after it sent input: tap Alt first.
    Send-ScanKey $script:AltScancode $false $false
    Send-ScanKey $script:AltScancode $false $true
    [void][Sfxt.E2e.GameWindow]::ShowWindow($hwnd, $script:SW_RESTORE)
    [void][Sfxt.E2e.GameWindow]::SetForegroundWindow($hwnd)
    Start-Sleep -Milliseconds 150
    [Sfxt.E2e.GameWindow]::GetForegroundWindow() -eq $hwnd
}

function Save-GameShot {
    <#
    Saves a PNG of the process's game window. Returns how it was taken: 'print' (PrintWindow), 'duplicate' (DXGI
    desktop duplication) or 'screen' (CopyFromScreen), with '-blank' appended when the best picture there was is all
    black; $null when there is no window or no picture at all. It never throws for those: a picture must not fail a run.

    Auto tries PrintWindow, which needs no focus and sees a window behind others; a D3D9 game it cannot read (the test
    PC's fullscreen one) comes back black. Then, with the game in front, the screen by duplication. Only without
    -NoFocus does it bring the window to the front for that (an Alt tap and SetForegroundWindow): a focus change can
    minimise a fullscreen game, so the test PC's shot agent passes -NoFocus. Duplication and the screen read only the
    desktop of the caller's own session, so on the test PC this runs in the console session (TestPc.psm1's agent).
    #>
    param(
        [Parameter(Mandatory)][int]$ProcessId,
        [Parameter(Mandatory)][string]$Path,
        [ValidateSet('Auto', 'Print', 'Duplicate', 'Screen')][string]$Method = 'Auto',
        [switch]$NoFocus
    )
    $hwnd = [Sfxt.E2e.GameWindow]::Find($ProcessId)
    if ($hwnd -eq [IntPtr]::Zero) { return $null }
    New-Item -ItemType Directory -Force (Split-Path $Path -Parent) | Out-Null
    # The ways to try, in order; Auto moves on past a black picture and keeps the first one in case nothing is better.
    $ways = [System.Collections.Generic.List[string]]::new()
    if ($Method -in 'Auto', 'Print') { $ways.Add('print') }
    if ($Method -in 'Auto', 'Duplicate') { $ways.Add('duplicate') }
    if ($Method -in 'Auto', 'Screen') { $ways.Add('screen') }
    $bmp = $null
    $how = $null
    $blank = $null
    $blankHow = $null
    try {
        foreach ($way in $ways) {
            if ($way -ne 'print') {
                # Duplication and the screen take whatever covers the window: only with the game really in front.
                if (-not (Test-ForegroundWindow $hwnd) -and ($NoFocus -or -not (Set-GameWindowFront $hwnd))) { break }
            }
            $b = switch ($way) {
                'print' { New-PrintedBitmap $hwnd }
                'duplicate' { New-DuplicatedBitmap $hwnd }
                'screen' { New-ScreenBitmap $hwnd }
            }
            if (-not $b) { continue }
            if ($Method -eq 'Auto' -and (Test-BlankBitmap $b)) {
                if ($blank) { $b.Dispose() } else { $blank = $b; $blankHow = $way }
                continue
            }
            $bmp = $b; $how = $way
            break
        }
        if (-not $bmp -and $blank) { $bmp = $blank; $blank = $null; $how = "$blankHow-blank" }
        if (-not $bmp) { return $null }
        $bmp.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
        return $how
    } finally {
        if ($bmp) { $bmp.Dispose() }
        if ($blank) { $blank.Dispose() }
    }
}

function Set-GameWindowTiles {
    <# Tiles the processes' windows left to right, top to bottom (2x2 at 960x540 for four instances). #>
    param([Parameter(Mandatory)][int[]]$ProcessIds, [int]$Width = 960, [int]$Height = 540, [int]$Columns = 2)
    for ($i = 0; $i -lt $ProcessIds.Count; $i++) {
        if (-not $ProcessIds[$i]) { continue }   # 0 keeps the slot of an instance with no game yet
        $hwnd = [Sfxt.E2e.GameWindow]::Find($ProcessIds[$i])
        if ($hwnd -eq [IntPtr]::Zero) { continue }
        $x = ($i % $Columns) * $Width
        $y = [math]::Floor($i / $Columns) * $Height
        [void][Sfxt.E2e.GameWindow]::MoveWindow($hwnd, $x, $y, $Width, $Height, $true)
    }
}

function Send-GameKeys {
    <#
    Types keys into one game window (Enter, Down, Z*200 = held 200 ms). Needs the window in front, so prefer
    SFXT_PRESS for unattended runs; this is for screens the press file cannot reach.
    #>
    param([Parameter(Mandatory)][int]$ProcessId, [Parameter(Mandatory)][string[]]$Keys)
    $hwnd = [Sfxt.E2e.GameWindow]::Find($ProcessId)
    if ($hwnd -eq [IntPtr]::Zero) { throw "process $ProcessId has no window" }
    foreach ($k in $Keys) {
        $name, $hold = $k -split '\*'
        if (-not $script:Scancodes.ContainsKey($name)) { throw "unknown key '$name' ($($script:Scancodes.Keys -join ', '))" }
        # Never type into another window: Windows may refuse to hand the game the focus.
        if (-not (Set-GameWindowFront $hwnd)) { throw "the game window of $ProcessId is not in front: stopped before $name" }
        $ms = if ($hold) { [int]$hold } else { 80 }
        $extended = $name -in $script:ExtendedKeys
        Send-ScanKey $script:Scancodes[$name] $extended $false
        Start-Sleep -Milliseconds $ms
        Send-ScanKey $script:Scancodes[$name] $extended $true
        Start-Sleep -Milliseconds 250
    }
}

Export-ModuleMember -Function Get-GameWindow, Wait-GameWindow, Save-GameShot, Set-GameWindowTiles, Send-GameKeys
