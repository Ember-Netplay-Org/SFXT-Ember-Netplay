# The game windows of an e2e run, by process id: find, tile, photograph, type into. It takes over
# D:\sfxt-re\tools\game-drive.ps1 (which always used the first SFTK process) for N instances. TEST_PLAN §5.8.
#
# Pictures use PrintWindow(PW_RENDERFULLCONTENT), which also captures windows behind others, so four instances need
# no focus changes. Whether it returns the D3D9 frame is not proven for SFxT (TEST_PLAN §5.8, U15): a picture that
# comes back all black falls back to bringing the window to the front and copying the screen.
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
    Saves a PNG of the process's game window. Returns 'print' or 'screen' (how it was taken), or $null when there is
    no window or no picture could be taken; it never throws for those, a picture must not fail a run.
    #>
    param(
        [Parameter(Mandatory)][int]$ProcessId,
        [Parameter(Mandatory)][string]$Path,
        [ValidateSet('Auto', 'Print', 'Screen')][string]$Method = 'Auto'
    )
    $hwnd = [Sfxt.E2e.GameWindow]::Find($ProcessId)
    if ($hwnd -eq [IntPtr]::Zero) { return $null }
    New-Item -ItemType Directory -Force (Split-Path $Path -Parent) | Out-Null
    $bmp = $null
    $how = $null
    try {
        if ($Method -ne 'Screen') {
            $bmp = New-PrintedBitmap $hwnd
            if ($bmp -and $Method -eq 'Auto' -and (Test-BlankBitmap $bmp)) { $bmp.Dispose(); $bmp = $null }
            if ($bmp) { $how = 'print' }
        }
        # CopyFromScreen takes whatever covers the window: only when the game is really in front.
        if (-not $bmp -and $Method -ne 'Print' -and (Set-GameWindowFront $hwnd)) {
            $bmp = New-ScreenBitmap $hwnd
            if ($bmp) { $how = 'screen' }
        }
        if (-not $bmp) { return $null }
        $bmp.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
        return $how
    } finally {
        if ($bmp) { $bmp.Dispose() }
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
