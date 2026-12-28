# Pauses the emulator window that emu.ps1 opened (its own key, F4), so it does nothing between two tests
param([string]$PidFile)
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class W {
  public delegate bool Cb(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(Cb c, IntPtr p);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
$p = Get-Process -Id ([int](Get-Content $PidFile)) -ErrorAction SilentlyContinue
if ($p -and $p.ProcessName -eq 'azahar') {
  $id = $p.Id
  $cb = [W+Cb]{ param($h, $x) $o = 0; [void][W]::GetWindowThreadProcessId($h, [ref]$o)
    if ($o -eq $id -and [W]::IsWindowVisible($h)) { [void][W]::PostMessage($h, 7, [IntPtr]::Zero, [IntPtr]::Zero); [void][W]::PostMessage($h, 0x100, [IntPtr]0x73, [IntPtr]0x3E0001); [void][W]::PostMessage($h, 0x101, [IntPtr]0x73, [IntPtr]0xC03E0001L); [void][W]::PostMessage($h, 8, [IntPtr]::Zero, [IntPtr]::Zero) }
    return $true }
  [void][W]::EnumWindows($cb, [IntPtr]::Zero)
}
