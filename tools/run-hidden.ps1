# Run a GUI program on a private, never-displayed Windows desktop so it can't
# steal focus or show windows on the user's real desktop.
# usage: powershell -File tools/run-hidden.ps1 [-Timeout 30] <exe> [args...]
param([int]$Timeout = 30, [Parameter(Mandatory, Position = 0)][string]$Exe, [Parameter(ValueFromRemainingArguments)][string[]]$ArgList)
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class HD {
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] public struct SI { public int cb; public string r, desktop, title; public int x,y,xs,ys,xc,yc,fill,flags; public short show, res2; public IntPtr res2p, hin, hout, herr; }
  [StructLayout(LayoutKind.Sequential)] public struct PI { public IntPtr hProcess, hThread; public int pid, tid; }
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr CreateDesktopW(string n, IntPtr d, IntPtr dm, int f, uint access, IntPtr sa);
  [DllImport("user32.dll")] public static extern bool CloseDesktop(IntPtr h);
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool CreateProcessW(string app, string cmd, IntPtr pa, IntPtr ta, bool inh, uint fl, IntPtr env, string cwd, ref SI si, out PI pi);
  [DllImport("kernel32.dll")] public static extern uint WaitForSingleObject(IntPtr h, uint ms);
  [DllImport("kernel32.dll")] public static extern bool GetExitCodeProcess(IntPtr h, out uint c);
  [DllImport("kernel32.dll")] public static extern bool TerminateProcess(IntPtr h, uint c);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
}
"@
$name = "nanokit_hidden_" + $PID
$d = [HD]::CreateDesktopW($name, [IntPtr]::Zero, [IntPtr]::Zero, 0, 0x10000000, [IntPtr]::Zero)  # GENERIC_ALL
if ($d -eq [IntPtr]::Zero) { Write-Error "CreateDesktop failed"; exit 1 }
$si = New-Object HD+SI; $si.cb = [Runtime.InteropServices.Marshal]::SizeOf($si); $si.desktop = $name
$pi = New-Object HD+PI
$exe = (Resolve-Path $Exe).Path
$cmd = '"' + $exe + '" ' + ($ArgList -join ' ')
if (-not [HD]::CreateProcessW($exe, $cmd, [IntPtr]::Zero, [IntPtr]::Zero, $false, 0, [IntPtr]::Zero, (Get-Location).Path, [ref]$si, [ref]$pi)) { Write-Error ("CreateProcess failed: " + [Runtime.InteropServices.Marshal]::GetLastWin32Error()); [HD]::CloseDesktop($d) | Out-Null; exit 1 }
$w = [HD]::WaitForSingleObject($pi.hProcess, $Timeout * 1000)
if ($w -ne 0) { [HD]::TerminateProcess($pi.hProcess, 1) | Out-Null; Write-Host "timeout: killed after ${Timeout}s" }
$code = 0; [HD]::GetExitCodeProcess($pi.hProcess, [ref]$code) | Out-Null
[HD]::CloseHandle($pi.hProcess) | Out-Null; [HD]::CloseHandle($pi.hThread) | Out-Null; [HD]::CloseDesktop($d) | Out-Null
exit $code
