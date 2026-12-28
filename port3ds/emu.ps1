# Keeps one Azahar window open: starts it if needed, otherwise reloads the program in it (Restart hotkey, F6)
# without taking the keyboard focus: Qt only accepts hotkeys in an active window, so it is told that it has the focus. Only touches the process it started itself (azahar.pid).
param([string]$Exe, [string]$Rom, [string]$PidFile)
Add-Type @'
using System; using System.Text; using System.Runtime.InteropServices;
public static class W {
  public delegate bool Cb(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(Cb c, IntPtr p);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
$p = $null
if (Test-Path $PidFile) { $p = Get-Process -Id ([int](Get-Content $PidFile)) -ErrorAction SilentlyContinue }
if ($p -and $p.ProcessName -eq 'azahar') {
  $id = $p.Id
  $cb = [W+Cb]{ param($h, $x) $o = 0; [void][W]::GetWindowThreadProcessId($h, [ref]$o)
    if ($o -eq $id -and [W]::IsWindowVisible($h)) { [void][W]::PostMessage($h, 7, [IntPtr]::Zero, [IntPtr]::Zero); [void][W]::PostMessage($h, 0x100, [IntPtr]0x75, [IntPtr]0x400001); [void][W]::PostMessage($h, 0x101, [IntPtr]0x75, [IntPtr]0xC0400001L); [void][W]::PostMessage($h, 8, [IntPtr]::Zero, [IntPtr]::Zero) }
    return $true }
  [void][W]::EnumWindows($cb, [IntPtr]::Zero); "reload sent to $id"
} else {
  $p = Start-Process -FilePath $Exe -ArgumentList '-w', "`"$Rom`"" -WorkingDirectory (Split-Path $Exe) -PassThru
  $p.Id | Set-Content $PidFile; "started $($p.Id)"
}
