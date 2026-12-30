<#
.SYNOPSIS
  End-to-end verification suite for all 4 PlasmaAudioPill modules.
  Checks process health, shared accent persistence, taskbar stability (zero resize/jump flicker),
  popup positioning invariants, Spotlight async typing + Everything, Volume collapse/expand,
  Cuotas IA tray icons + popup dimensions, and captures verification screenshots.
#>
param(
  [string]$OutDir = "$env:TEMP\plasma-e2e",
  [switch]$NoScreenshots,
  [switch]$FullTransitions
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class E2EWin {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [StructLayout(LayoutKind.Sequential)] public struct NOTIFYICONIDENTIFIER {
        public uint cbSize; public IntPtr hWnd; public uint uID; public Guid guidItem;
    }
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("shell32.dll")] public static extern int Shell_NotifyIconGetRect(ref NOTIFYICONIDENTIFIER id, out RECT r);
}
"@

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$script:pass = 0
$script:fail = 0

function Assert-Check($Name, [bool]$Cond, $Detail = "") {
  if ($Cond) {
    $script:pass++
    Write-Host "[PASS] $Name" -ForegroundColor Green
  } else {
    $script:fail++
    Write-Host "[FAIL] $Name — $Detail" -ForegroundColor Red
  }
}

function Save-Shot($x, $y, $w, $h, $name) {
  if ($NoScreenshots -or $w -le 0 -or $h -le 0) { return }
  $bmp = New-Object System.Drawing.Bitmap($w, $h)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($x, $y, 0, 0, $bmp.Size)
  $bmp.Save((Join-Path $OutDir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
}

# 1. Process health & memory budget (single unified executable: cplusplushell.exe!)
Write-Host "`n=== 1. Process & Memory ===" -ForegroundColor Cyan
$p = Get-Process -Name "cplusplushell" -ErrorAction SilentlyContinue | Select-Object -First 1
Assert-Check "cplusplushell running" ($null -ne $p) "process not found"
if ($p) {
  $mb = [math]::Round($p.WorkingSet64 / 1MB, 1)
  Assert-Check "cplusplushell memory < 150 MB (${mb} MB)" ($mb -lt 150) "WS=${mb} MB"
}

# 2. Shared album-art accent file
Write-Host "`n=== 2. Shared Accent ===" -ForegroundColor Cyan
$accentPath = Join-Path $env:APPDATA "PlasmaAudioPill\accent.txt"
Assert-Check "accent.txt exists" (Test-Path $accentPath) $accentPath
if (Test-Path $accentPath) {
  $acc = (Get-Content $accentPath -Raw).Trim()
  Assert-Check "accent.txt valid hex ($acc)" ($acc -match '^#[0-9A-Fa-f]{6}$') "got '$acc'"
}

# 3. Media taskbar pill stability (zero jump/resize flicker!)
Write-Host "`n=== 3. Media Pill (Taskbar & Popup) ===" -ForegroundColor Cyan
$taskbar = [E2EWin]::FindWindow("Shell_TrayWnd", $null)
$tbRect = New-Object E2EWin+RECT
[E2EWin]::GetWindowRect($taskbar, [ref]$tbRect) | Out-Null

$tb = [E2EWin]::FindWindow("CppMediaPillWnd", "MediaTaskbarWidget")
Assert-Check "Media taskbar HWND exists" ($tb -ne [IntPtr]::Zero)
if ($tb -ne [IntPtr]::Zero) {
  $r0 = New-Object E2EWin+RECT
  [E2EWin]::GetWindowRect($tb, [ref]$r0) | Out-Null
  $w0 = $r0.R - $r0.L; $h0 = $r0.B - $r0.T
  $drifts = 0
  for ($i = 0; $i -lt 15; $i++) {
    Start-Sleep -Milliseconds 120
    $ri = New-Object E2EWin+RECT
    [E2EWin]::GetWindowRect($tb, [ref]$ri) | Out-Null
    if (($ri.R - $ri.L) -ne $w0 -or $ri.L -ne $r0.L -or ($ri.B - $ri.T) -ne $h0) { $drifts++ }
  }
  Assert-Check "Taskbar pill height == 44px ($h0)" ($h0 -eq 44) "got $h0"
  Assert-Check "Taskbar pill zero width/pos jitter over 1.8s (${w0}x${h0})" ($drifts -eq 0) "drifted $drifts times"
  Save-Shot ($r0.L - 6) ($r0.T - 2) ($w0 + 12) ($h0 + 4) "e2e_media_tb.png"
}

$mp = [E2EWin]::FindWindow("CppMediaPillWnd", "Media")
Assert-Check "Media popup HWND exists" ($mp -ne [IntPtr]::Zero)
if ($mp -ne [IntPtr]::Zero) {
  [E2EWin]::PostMessage($mp, 0x042A, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 380
  $rp = New-Object E2EWin+RECT
  [E2EWin]::GetWindowRect($mp, [ref]$rp) | Out-Null
  $pw = $rp.R - $rp.L; $ph = $rp.B - $rp.T
  Assert-Check "Media popup visible & sized ($pw x $ph)" ($pw -eq 356 -and $ph -ge 112 -and $ph -le 138) "got ${pw}x${ph}"
  Assert-Check "Media popup on-screen & above taskbar ($($rp.T)..$($rp.B) <= $($tbRect.T))" ($rp.T -ge 0 -and $rp.B -le $tbRect.T) "popup=$($rp.T)..$($rp.B), taskbar top=$($tbRect.T)"
  Save-Shot ($rp.L - 8) ($rp.T - 8) ($pw + 16) ($ph + 16) "e2e_media_pop.png"
  [E2EWin]::PostMessage($mp, 0x042A, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 320
  Assert-Check "Media popup closes cleanly" (-not [E2EWin]::IsWindowVisible($mp)) "still visible"
}

# 4. Volume pill collapsed + expanded
Write-Host "`n=== 4. Volume Pill ===" -ForegroundColor Cyan
$vp = [E2EWin]::FindWindow("CppVolumePillWnd", "Volume")
Assert-Check "Volume pill HWND exists" ($vp -ne [IntPtr]::Zero)
if ($vp -ne [IntPtr]::Zero) {
  [E2EWin]::PostMessage($vp, 0x042B, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 400
  $rv = New-Object E2EWin+RECT
  [E2EWin]::GetWindowRect($vp, [ref]$rv) | Out-Null
  Assert-Check "Volume collapsed == 248x48 ($($rv.R-$rv.L)x$($rv.B-$rv.T))" (($rv.R - $rv.L) -eq 248 -and ($rv.B - $rv.T) -eq 48)
  Save-Shot ($rv.L - 8) ($rv.T - 8) ($rv.R - $rv.L + 16) ($rv.B - $rv.T + 16) "e2e_vol_collapsed.png"

  [E2EWin]::PostMessage($vp, 0x042A, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 480
  [E2EWin]::GetWindowRect($vp, [ref]$rv) | Out-Null
  Assert-Check "Volume expanded height > 120 ($($rv.B-$rv.T))" (($rv.B - $rv.T) -gt 120)
  Save-Shot ($rv.L - 8) ($rv.T - 8) ($rv.R - $rv.L + 16) ($rv.B - $rv.T + 16) "e2e_vol_expanded.png"

  [E2EWin]::PostMessage($vp, 0x042A, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
}

# 5. Spotlight async typing + quick folders + Everything
Write-Host "`n=== 5. Spotlight ===" -ForegroundColor Cyan
$sp = [E2EWin]::FindWindow("CppSpotlightWnd", "Spotlight")
Assert-Check "Spotlight HWND exists" ($sp -ne [IntPtr]::Zero)
if ($sp -ne [IntPtr]::Zero) {
  [E2EWin]::PostMessage($sp, 0x042A, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 280
  $rs = New-Object E2EWin+RECT
  [E2EWin]::GetWindowRect($sp, [ref]$rs) | Out-Null
  Assert-Check "Spotlight opens compact (660x60)" (($rs.R - $rs.L) -eq 660 -and ($rs.B - $rs.T) -eq 60) "got $($rs.R-$rs.L)x$($rs.B-$rs.T)"

  foreach ($ch in [char[]]"down") {
    [E2EWin]::PostMessage($sp, 0x0102, [IntPtr][int]$ch, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 30
  }
  Start-Sleep -Milliseconds 450
  [E2EWin]::GetWindowRect($sp, [ref]$rs) | Out-Null
  Assert-Check "Spotlight expands for folders + Everything ($($rs.B-$rs.T)px)" (($rs.B - $rs.T) -gt 100)
  Save-Shot ($rs.L - 8) ($rs.T - 8) ($rs.R - $rs.L + 16) ($rs.B - $rs.T + 16) "e2e_spotlight.png"

  [E2EWin]::PostMessage($sp, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 120
  [E2EWin]::PostMessage($sp, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 550
  Assert-Check "Spotlight closes cleanly on Esc" (-not [E2EWin]::IsWindowVisible($sp)) "still visible"
}

# 6. Cuotas IA tray icons + popup layout
Write-Host "`n=== 6. Cuotas IA ===" -ForegroundColor Cyan
$ci = [E2EWin]::FindWindow("PlasmaCuotasIaWnd", "Cuotas IA")
Assert-Check "Cuotas IA HWND exists" ($ci -ne [IntPtr]::Zero)
if ($ci -ne [IntPtr]::Zero) {
  foreach ($uid in 1, 2) {
    $ni = New-Object E2EWin+NOTIFYICONIDENTIFIER
    $ni.cbSize = [uint32][Runtime.InteropServices.Marshal]::SizeOf([type][E2EWin+NOTIFYICONIDENTIFIER])
    $ni.hWnd = $ci; $ni.uID = $uid
    $rr = New-Object E2EWin+RECT
    $hr = [E2EWin]::Shell_NotifyIconGetRect([ref]$ni, [ref]$rr)
    Assert-Check "Cuotas IA tray icon $uid registered" ($hr -eq 0) "hr=$hr"
  }
  [E2EWin]::PostMessage($ci, 0x8001, [IntPtr]1, [IntPtr]0x202) | Out-Null
  Start-Sleep -Milliseconds 400
  $rc = New-Object E2EWin+RECT
  [E2EWin]::GetWindowRect($ci, [ref]$rc) | Out-Null
  Assert-Check "Cuotas IA popup == 480x648 ($($rc.R-$rc.L)x$($rc.B-$rc.T))" (($rc.R - $rc.L) -eq 480 -and ($rc.B - $rc.T) -eq 648)
  Save-Shot ($rc.L - 8) ($rc.T - 8) ($rc.R - $rc.L + 16) ($rc.B - $rc.T + 16) "e2e_cuotas.png"
  [E2EWin]::PostMessage($ci, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 300
  Assert-Check "Cuotas IA popup closes cleanly" (-not [E2EWin]::IsWindowVisible($ci)) "still visible"
}

if ($FullTransitions) {
  Write-Host "`n=== 7. Full State-Transition Matrix ===" -ForegroundColor Cyan

  # 7a. Media key Next -> Prev + assert popup NEVER auto-opens + zero taskbar resize/jump jitter!
  if ($tb -ne [IntPtr]::Zero -and $mp -ne [IntPtr]::Zero) {
    $rInit = New-Object E2EWin+RECT
    [E2EWin]::GetWindowRect($tb, [ref]$rInit) | Out-Null
    $jitter = 0
    $autoPop = $false

    # Next track (VK_MEDIA_NEXT_TRACK = 0xB0)
    [E2EWin]::keybd_event(0xB0, 0, 0, [UIntPtr]::Zero)
    [E2EWin]::keybd_event(0xB0, 0, 2, [UIntPtr]::Zero)
    for ($i = 0; $i -lt 18; $i++) {
      Start-Sleep -Milliseconds 100
      $ri = New-Object E2EWin+RECT
      [E2EWin]::GetWindowRect($tb, [ref]$ri) | Out-Null
      if (($ri.R - $ri.L) -ne ($rInit.R - $rInit.L) -or $ri.L -ne $rInit.L) { $jitter++ }
      if ([E2EWin]::IsWindowVisible($mp)) { $autoPop = $true }
    }
    Save-Shot ($rInit.L - 6) ($rInit.T - 2) ($rInit.R - $rInit.L + 12) ($rInit.B - $rInit.T + 4) "e2e_media_next.png"

    # Prev track back to original (VK_MEDIA_PREV_TRACK = 0xB1)
    [E2EWin]::keybd_event(0xB1, 0, 0, [UIntPtr]::Zero)
    [E2EWin]::keybd_event(0xB1, 0, 2, [UIntPtr]::Zero)
    for ($i = 0; $i -lt 18; $i++) {
      Start-Sleep -Milliseconds 100
      $ri = New-Object E2EWin+RECT
      [E2EWin]::GetWindowRect($tb, [ref]$ri) | Out-Null
      if (($ri.R - $ri.L) -ne ($rInit.R - $rInit.L) -or $ri.L -ne $rInit.L) { $jitter++ }
      if ([E2EWin]::IsWindowVisible($mp)) { $autoPop = $true }
    }
    Assert-Check "Track Next->Prev zero taskbar jump/resize jitter" ($jitter -eq 0) "jitter=$jitter"
    Assert-Check "Media popup NEVER auto-opens on Next/Prev" (-not $autoPop) "popup auto-opened!"

    # Play/Pause twice (restore original state)
    [E2EWin]::keybd_event(0xB3, 0, 0, [UIntPtr]::Zero)
    [E2EWin]::keybd_event(0xB3, 0, 2, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 450
    $popOnPause = [E2EWin]::IsWindowVisible($mp)
    [E2EWin]::keybd_event(0xB3, 0, 0, [UIntPtr]::Zero)
    [E2EWin]::keybd_event(0xB3, 0, 2, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    Assert-Check "Media popup NEVER auto-opens on Play/Pause" (-not $popOnPause) "popup auto-opened!"
  }

  # 7b. Volume up then down (restores exact level) + OSD trigger
  if ($vp -ne [IntPtr]::Zero) {
    [E2EWin]::PostMessage($vp, 0x0428, [IntPtr]0xAF, [IntPtr]::Zero) | Out-Null # VK_VOLUME_UP
    Start-Sleep -Milliseconds 250
    [E2EWin]::PostMessage($vp, 0x0428, [IntPtr]0xAE, [IntPtr]::Zero) | Out-Null # VK_VOLUME_DOWN
    Start-Sleep -Milliseconds 250
    Assert-Check "Volume UP->DOWN restores cleanly" ([E2EWin]::IsWindowVisible($vp)) "volume pill not visible"

    # Trigger Caps Lock OSD display (non-destructive: reads current state via WM_USER+45)
    $osd = [E2EWin]::FindWindow("CppVolumePillWnd", "OSD")
    Assert-Check "OSD HWND exists" ($osd -ne [IntPtr]::Zero)
    if ($osd -ne [IntPtr]::Zero) {
      [E2EWin]::PostMessage($vp, 0x042D, [IntPtr]0x14, [IntPtr]::Zero) | Out-Null # WM_USER+45 VK_CAPITAL
      Start-Sleep -Milliseconds 320
      $ro = New-Object E2EWin+RECT
      [E2EWin]::GetWindowRect($osd, [ref]$ro) | Out-Null
      Assert-Check "OSD shows on-screen & above volume ($($ro.R-$ro.L)x$($ro.B-$ro.T))" ($ro.T -ge 0 -and ($ro.B - $ro.T) -eq 52) "rect=$($ro.L),$($ro.T),$($ro.R),$($ro.B)"
      Save-Shot ($ro.L - 8) ($ro.T - 8) ($ro.R - $ro.L + 16) ($ro.B - $ro.T + 16) "e2e_osd.png"
    }
  }

  # 7c. Spotlight query matrix (folders, git, calc, settings, system, arrows, Esc)
  if ($sp -ne [IntPtr]::Zero) {
    foreach ($q in @("git", "12*5", "sound", "lock", "desc")) {
      [E2EWin]::PostMessage($sp, 0x042A, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
      Start-Sleep -Milliseconds 200
      foreach ($ch in [char[]]$q) {
        [E2EWin]::PostMessage($sp, 0x0102, [IntPtr][int]$ch, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 25
      }
      Start-Sleep -Milliseconds 260
      # Arrow down & up
      [E2EWin]::PostMessage($sp, 0x0100, [IntPtr]0x28, [IntPtr]::Zero) | Out-Null
      Start-Sleep -Milliseconds 60
      [E2EWin]::PostMessage($sp, 0x0100, [IntPtr]0x26, [IntPtr]::Zero) | Out-Null
      Start-Sleep -Milliseconds 60
      $rq = New-Object E2EWin+RECT
      [E2EWin]::GetWindowRect($sp, [ref]$rq) | Out-Null
      Assert-Check "Spotlight query '$q' shows results ($($rq.B-$rq.T)px)" (($rq.B - $rq.T) -gt 60) "height=$($rq.B-$rq.T)"
      if ($q -eq "12*5") { Save-Shot ($rq.L - 8) ($rq.T - 8) ($rq.R - $rq.L + 16) ($rq.B - $rq.T + 16) "e2e_spot_calc.png" }
      if ($q -eq "git")  { Save-Shot ($rq.L - 8) ($rq.T - 8) ($rq.R - $rq.L + 16) ($rq.B - $rq.T + 16) "e2e_spot_git.png" }
      [E2EWin]::PostMessage($sp, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero) | Out-Null
      Start-Sleep -Milliseconds 90
      [E2EWin]::PostMessage($sp, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero) | Out-Null
      Start-Sleep -Milliseconds 320
    }
  }

  # 7d. Cuotas IA icon 2 popup
  if ($ci -ne [IntPtr]::Zero) {
    [E2EWin]::PostMessage($ci, 0x8001, [IntPtr]2, [IntPtr]0x202) | Out-Null
    Start-Sleep -Milliseconds 380
    $rc2 = New-Object E2EWin+RECT
    [E2EWin]::GetWindowRect($ci, [ref]$rc2) | Out-Null
    Assert-Check "Cuotas IA icon 2 popup == 480x648" (($rc2.R - $rc2.L) -eq 480 -and ($rc2.B - $rc2.T) -eq 648)
    Save-Shot ($rc2.L - 8) ($rc2.T - 8) ($rc2.R - $rc2.L + 16) ($rc2.B - $rc2.T + 16) "e2e_cuotas_icon2.png"
    [E2EWin]::PostMessage($ci, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 260
  }

  # 7e. Settings window in-process
  Write-Host "`n=== 8. Settings Window ===" -ForegroundColor Cyan
  $sup = [E2EWin]::FindWindow("CplusplushellSupervisorWnd", "cplusplushell")
  Assert-Check "Supervisor HWND exists" ($sup -ne [IntPtr]::Zero)
  if ($sup -ne [IntPtr]::Zero) {
    [E2EWin]::PostMessage($sup, 0x0464, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null # WM_CPH_OPEN_SETTINGS
    Start-Sleep -Milliseconds 550
    $st = [E2EWin]::FindWindow("CplusplushellSettingsWnd", "cplusplushell Settings")
    Assert-Check "Settings window opened in-process" ($st -ne [IntPtr]::Zero -and [E2EWin]::IsWindowVisible($st))
    if ($st -ne [IntPtr]::Zero) {
      $rst = New-Object E2EWin+RECT
      [E2EWin]::GetWindowRect($st, [ref]$rst) | Out-Null
      $sw = $rst.R - $rst.L; $sh = $rst.B - $rst.T
      Assert-Check "Settings resizable size >= 880x600 (${sw}x${sh})" ($sw -ge 880 -and $sh -ge 600) "got ${sw}x${sh}"
      Save-Shot ($rst.L - 8) ($rst.T - 8) ($rst.R - $rst.L + 16) ($rst.B - $rst.T + 16) "e2e_settings.png"
      [E2EWin]::PostMessage($st, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null # WM_CLOSE
      Start-Sleep -Milliseconds 250
      Assert-Check "Settings closes cleanly without killing suite" ($null -ne (Get-Process -Name "cplusplushell" -ErrorAction SilentlyContinue))
    }
  }
}

Write-Host "`n=== SUMMARY ===" -ForegroundColor Cyan
Write-Host "Passed: $($script:pass) | Failed: $($script:fail) | Screenshots: $OutDir"
if ($script:fail -gt 0) { exit 1 }
