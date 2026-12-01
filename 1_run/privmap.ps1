$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Priv {
  [StructLayout(LayoutKind.Sequential)] public struct LUID { public uint Low; public int High; }
  [StructLayout(LayoutKind.Sequential)] public struct TOKEN_PRIVILEGES { public uint Count; public LUID Luid; public uint Attr; }
  [DllImport("advapi32.dll", SetLastError=true)] public static extern bool OpenProcessToken(IntPtr p, uint acc, out IntPtr tok);
  [DllImport("advapi32.dll", SetLastError=true)] public static extern bool LookupPrivilegeValue(string sys, string name, out LUID luid);
  [DllImport("advapi32.dll", SetLastError=true)] public static extern bool AdjustTokenPrivileges(IntPtr tok, bool dis, ref TOKEN_PRIVILEGES tp, uint len, IntPtr prev, IntPtr ret);
  [DllImport("kernel32.dll")] public static extern IntPtr GetCurrentProcess();
  public static bool Enable(string name) {
    IntPtr tok;
    if (!OpenProcessToken(GetCurrentProcess(), 0x28, out tok)) return false;
    LUID luid;
    if (!LookupPrivilegeValue(null, name, out luid)) return false;
    TOKEN_PRIVILEGES tp = new TOKEN_PRIVILEGES();
    tp.Count = 1; tp.Luid = luid; tp.Attr = 2; // SE_PRIVILEGE_ENABLED
    bool ok = AdjustTokenPrivileges(tok, false, ref tp, 0, IntPtr.Zero, IntPtr.Zero);
    return ok && Marshal.GetLastWin32Error() == 0;
  }
}
"@
$ok = [Priv]::Enable('SeLoadDriverPrivilege')
"enable=$ok"
Set-Location 'C:\Users\hgjk\Downloads\podkladka\podkladka\1_run'
$p = Start-Process -FilePath '.\kd2.exe' -ArgumentList 'driver.sys' -NoNewWindow -PassThru -Wait -RedirectStandardOutput 'C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\kd7.txt' -RedirectStandardError 'C:\Users\hgjk\Downloads\podkladka\podkladka\1_run\kd7err.txt'
"exit=$($p.ExitCode)"
