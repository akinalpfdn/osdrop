<#
.SYNOPSIS
  Run an opt-in Windows cursor bitmap regression probe in the logged-in session.
.DESCRIPTION
  Stop Osdrop or keep all input on this PC. The probe temporarily replaces the
  system arrow, then reloads the current user scheme even when an assertion fails.
  Copy reproduces the old restoration path; Scheme adds the user-context reload.
  Neither mode exercises the Osdrop pipe or an actual crossing.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('Copy', 'Scheme')]
    [string]$RestoreMode,
    [Parameter(Mandatory)]
    [string]$OutputDirectory,
    [ValidateRange(1, 100)]
    [int]$Cycles = 10
)

$ErrorActionPreference = 'Stop'
if (-not [Environment]::UserInteractive -or (Get-Process -Id $PID).SessionId -eq 0) {
    throw 'Run this probe from the interactive desktop of the logged-in user.'
}
if (Test-Path -LiteralPath $OutputDirectory) {
    throw 'Choose a new output directory to avoid overwriting previous evidence.'
}
$output = (New-Item -ItemType Directory -Path $OutputDirectory).FullName

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class CursorRegression
{
    const uint Arrow = 32512;
    [StructLayout(LayoutKind.Sequential)]
    struct IconInfo
    {
        [MarshalAs(UnmanagedType.Bool)] public bool IsIcon;
        public uint X, Y;
        public IntPtr Mask, Color;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct Bitmap
    {
        public int Type, Width, Height, Stride;
        public ushort Planes, BitsPerPixel;
        public IntPtr Bits;
    }
    public sealed class Image
    {
        public int Width, Height, Stride, MaskStride, MaskHeight;
        public uint X, Y;
        public byte[] Pixels, Mask;
    }
    [DllImport("user32", EntryPoint = "LoadCursorW", SetLastError = true)]
    static extern IntPtr LoadCursor(IntPtr module, IntPtr name);
    [DllImport("user32", EntryPoint = "CopyIcon", SetLastError = true)]
    static extern IntPtr CopyCursor(IntPtr cursor);
    [DllImport("user32", SetLastError = true)]
    static extern IntPtr CreateCursor(IntPtr module, int x, int y, int width, int height,
                                      byte[] andMask, byte[] xorMask);
    [DllImport("user32", SetLastError = true)]
    static extern bool SetSystemCursor(IntPtr cursor, uint id);
    [DllImport("user32")] static extern bool DestroyCursor(IntPtr cursor);
    [DllImport("user32", SetLastError = true)]
    static extern bool GetIconInfo(IntPtr cursor, out IconInfo info);
    [DllImport("user32", SetLastError = true)]
    static extern bool SystemParametersInfoW(uint action, uint param, IntPtr value, uint flags);
    [DllImport("kernel32", EntryPoint = "GetModuleHandleW")]
    static extern IntPtr GetModuleHandle(IntPtr name);
    [DllImport("gdi32", EntryPoint = "GetObjectW", SetLastError = true)]
    static extern int GetObject(IntPtr source, int size, out Bitmap bitmap);
    [DllImport("gdi32", SetLastError = true)]
    static extern int GetBitmapBits(IntPtr bitmap, int size, [Out] byte[] bytes);
    [DllImport("gdi32")] static extern bool DeleteObject(IntPtr bitmap);

    static Exception Error(string api)
    {
        return new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(), api);
    }
    public static void Reload()
    {
        if (!SystemParametersInfoW(0x0057, 0, IntPtr.Zero, 0))
            throw Error("SPI_SETCURSORS");
    }
    static IntPtr Current()
    {
        IntPtr cursor = LoadCursor(IntPtr.Zero, new IntPtr(Arrow));
        if (cursor == IntPtr.Zero) throw Error("LoadCursorW");
        return cursor;
    }
    static void Install(ref IntPtr cursor)
    {
        if (!SetSystemCursor(cursor, Arrow)) throw Error("SetSystemCursor");
        cursor = IntPtr.Zero; // Consumed by SetSystemCursor on success.
    }
    public static void CaptureAndRelease()
    {
        const int size = 32;
        var andMask = new byte[size * size / 8];
        for (int i = 0; i < andMask.Length; ++i) andMask[i] = 255;
        IntPtr saved = CopyCursor(Current());
        if (saved == IntPtr.Zero) throw Error("CopyCursor");
        IntPtr blank = IntPtr.Zero;
        try
        {
            blank = CreateCursor(GetModuleHandle(IntPtr.Zero), 0, 0, size, size,
                                 andMask, new byte[andMask.Length]);
            if (blank == IntPtr.Zero) throw Error("CreateCursor");
            Install(ref blank);
            Install(ref saved);
        }
        finally
        {
            if (blank != IntPtr.Zero) DestroyCursor(blank);
            if (saved != IntPtr.Zero) DestroyCursor(saved);
        }
    }
    static byte[] ReadBitmap(IntPtr handle, out Bitmap bitmap)
    {
        if (GetObject(handle, Marshal.SizeOf(typeof(Bitmap)), out bitmap) == 0)
            throw Error("GetObjectW");
        var bytes = new byte[checked(bitmap.Stride * bitmap.Height)];
        if (GetBitmapBits(handle, bytes.Length, bytes) != bytes.Length)
            throw Error("GetBitmapBits");
        return bytes;
    }
    public static Image Sample()
    {
        IconInfo info;
        if (!GetIconInfo(Current(), out info)) throw Error("GetIconInfo");
        try
        {
            Bitmap color, mask;
            byte[] pixels = ReadBitmap(info.Color, out color);
            byte[] maskBytes = ReadBitmap(info.Mask, out mask);
            if (color.BitsPerPixel != 32 || mask.BitsPerPixel != 1)
                throw new NotSupportedException("Select a 32-bit alpha cursor scheme for this test.");
            return new Image { Width = color.Width, Height = color.Height, Stride = color.Stride,
                X = info.X, Y = info.Y, Pixels = pixels, Mask = maskBytes,
                MaskStride = mask.Stride, MaskHeight = mask.Height };
        }
        finally
        {
            if (info.Color != IntPtr.Zero) DeleteObject(info.Color);
            if (info.Mask != IntPtr.Zero) DeleteObject(info.Mask);
        }
    }
}
'@

Add-Type -AssemblyName System.Drawing
function Get-Hash([byte[]]$Bytes) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { [BitConverter]::ToString($sha.ComputeHash($Bytes)).Replace('-', '') }
    finally { $sha.Dispose() }
}
function Save-Sample($Image, $Baseline, [string]$Label) {
    $bmp = [Drawing.Bitmap]::new($Image.Width, $Image.Height)
    $changed = 0
    $alphaSum = 0
    $nonzero = 0
    try {
        for ($y = 0; $y -lt $Image.Height; $y++) {
            for ($x = 0; $x -lt $Image.Width; $x++) {
                $i = $y * $Image.Stride + $x * 4
                $b, $g, $r, $a = $Image.Pixels[$i..($i + 3)]
                if ($a) { $nonzero++ }
                $alphaSum += $a
                if ($Image.Width -eq $Baseline.Width -and $Image.Height -eq $Baseline.Height) {
                    $j = $y * $Baseline.Stride + $x * 4
                    if ($b -ne $Baseline.Pixels[$j] -or $g -ne $Baseline.Pixels[$j + 1] -or
                        $r -ne $Baseline.Pixels[$j + 2] -or $a -ne $Baseline.Pixels[$j + 3]) {
                        $changed++
                    }
                } else { $changed++ }
                $bmp.SetPixel($x, $y, [Drawing.Color]::FromArgb($a, $r, $g, $b))
            }
        }
        $bmp.Save((Join-Path $output "$Label.png"), [Drawing.Imaging.ImageFormat]::Png)
    } finally { $bmp.Dispose() }
    [IO.File]::WriteAllBytes((Join-Path $output "$Label.bgra"), $Image.Pixels)
    [IO.File]::WriteAllBytes((Join-Path $output "$Label.mask"), $Image.Mask)
    [pscustomobject]@{
        Sample = $Label
        Width = $Image.Width
        Height = $Image.Height
        Stride = $Image.Stride
        MaskStride = $Image.MaskStride
        MaskHeight = $Image.MaskHeight
        Hotspot = "$($Image.X),$($Image.Y)"
        ChangedPixels = $changed
        NonzeroAlphaPixels = $nonzero
        MeanAlpha = [Math]::Round($alphaSum / ($Image.Width * $Image.Height), 4)
        ColorSha256 = Get-Hash $Image.Pixels
        MaskSha256 = Get-Hash $Image.Mask
    }
}

$os = Get-CimInstance Win32_OperatingSystem
$key = Get-Item 'HKCU:\Control Panel\Cursors'
$prefs = Get-ItemProperty 'HKCU:\Software\Microsoft\Accessibility'
$scheme = $key.GetValue('')
$baseSize = $key.GetValue('CursorBaseSize')
$preference = $prefs.CursorSize
$rows = [Collections.Generic.List[object]]::new()
try {
    [CursorRegression]::Reload()
    $baseline = [CursorRegression]::Sample()
    $rows.Add((Save-Sample $baseline $baseline '00-baseline'))
    for ($round = 1; $round -le $Cycles; $round++) {
        [CursorRegression]::CaptureAndRelease()
        if ($RestoreMode -eq 'Scheme') { [CursorRegression]::Reload() }
        $rows.Add((Save-Sample ([CursorRegression]::Sample()) $baseline ('{0:D2}-return' -f $round)))
    }
} finally {
    [CursorRegression]::Reload()
}
$rows.Add((Save-Sample ([CursorRegression]::Sample()) $baseline '99-cleanup'))
$bad = @($rows | Where-Object {
    $_.ColorSha256 -ne $rows[0].ColorSha256 -or $_.MaskSha256 -ne $rows[0].MaskSha256 -or
    $_.Hotspot -ne $rows[0].Hotspot -or $_.Width -ne $rows[0].Width -or $_.Height -ne $rows[0].Height
})
$unchanged = $key.GetValue('') -eq $scheme -and $key.GetValue('CursorBaseSize') -eq $baseSize -and
    (Get-ItemProperty 'HKCU:\Software\Microsoft\Accessibility').CursorSize -eq $preference
$rows | Export-Csv -LiteralPath (Join-Path $output 'pixels.csv') -Encoding utf8 -NoTypeInformation
[pscustomobject]@{
    OSVersion = $os.Version
    Build = $os.BuildNumber
    Architecture = $os.OSArchitecture
    CursorScheme = $scheme
    CursorBaseSize = $baseSize
    CursorSize = $preference
    PreferencesUnchanged = $unchanged
    RestoreMode = $RestoreMode
    Cycles = $Cycles
    NonMatchingSamples = $bad.Count
    Result = if ($bad.Count -eq 0 -and $unchanged) { 'pass' } else { 'fail' }
    Samples = $rows.ToArray()
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $output 'result.json') -Encoding utf8
$rows | Format-Table Sample, ChangedPixels, NonzeroAlphaPixels, MeanAlpha
if ($bad.Count -gt 0 -or -not $unchanged) {
    throw "Cursor regression failed: $($bad.Count) sample(s) differ from the initial scheme."
}
