$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $repoRoot "dist"
$installDir = Join-Path $env:LOCALAPPDATA "Programs\cplusplushell"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"

# Stop running instances (new unified binary + all legacy separate binaries)
Stop-Process -Name cplusplushell,spotlight,volume-pill,media-pill,cuotas-ia,cuotas-ia-bar,settings,FluentFlyoutNative -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 350

# Build if unified executable is missing
if (-not (Test-Path (Join-Path $dist "cplusplushell.exe"))) {
  & (Join-Path $repoRoot "build.ps1")
}

# Remove legacy autostart entries & folders
foreach ($old in @("FluentFlyoutNative", "PlasmaSpotlight", "PlasmaVolumePill", "PlasmaMediaPill", "PlasmaCuotasIa")) {
  Remove-ItemProperty -Path $runKey -Name $old -ErrorAction SilentlyContinue
}
foreach ($oldDir in @(
  (Join-Path $env:LOCALAPPDATA "Programs\FluentFlyoutNative"),
  (Join-Path $env:LOCALAPPDATA "Programs\PlasmaAudioPill"),
  (Join-Path $env:LOCALAPPDATA "cuotas-ia-bar")
)) {
  if (Test-Path $oldDir) {
    Remove-Item -LiteralPath $oldDir -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host "Removed legacy $oldDir"
  }
}
$legacyStartup = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\Startup\cuotas-ia-bar.vbs"
if (Test-Path $legacyStartup) {
  Remove-Item -LiteralPath $legacyStartup -Force -ErrorAction SilentlyContinue
  Write-Host "Removed legacy $legacyStartup"
}

# Install unified binary + optional taskbar tweaks helper
New-Item -ItemType Directory -Force -Path $installDir | Out-Null
foreach ($file in @("cplusplushell.exe", "taskbar-tweaks.exe", "taskbar-tap.dll")) {
  $src = Join-Path $dist $file
  if (Test-Path $src) {
    Copy-Item -LiteralPath $src -Destination (Join-Path $installDir $file) -Force
    Write-Host "Installed $file -> $installDir\$file"
  }
}

$exe = Join-Path $installDir "cplusplushell.exe"
Set-ItemProperty -Path $runKey -Name "cplusplushell" -Value "`"$exe`""
Write-Host "Registered autostart cplusplushell -> $exe"

# Launch detached via WMI (zero console window)
$r = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{ CommandLine = "`"$exe`"" }
Write-Host "Launched cplusplushell.exe (PID=$($r.ProcessId), ReturnValue=$($r.ReturnValue))"
