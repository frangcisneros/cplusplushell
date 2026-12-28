$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $repoRoot "dist"
$installDir = Join-Path $env:LOCALAPPDATA "Programs\PlasmaAudioPill"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"

$modules = @(
  @{ Name = "spotlight";   RunName = "PlasmaSpotlight" },
  @{ Name = "volume-pill"; RunName = "PlasmaVolumePill" },
  @{ Name = "media-pill";  RunName = "PlasmaMediaPill" }
)

# Stop running instances (new and legacy)
Stop-Process -Name spotlight,volume-pill,media-pill,FluentFlyoutNative -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

# Build if any executable is missing
$missing = $modules | Where-Object { -not (Test-Path (Join-Path $dist "$($_.Name).exe")) }
if ($missing) {
  & (Join-Path $repoRoot "build.ps1")
}

# Remove legacy single-binary installation and autostart entry
Remove-ItemProperty -Path $runKey -Name "FluentFlyoutNative" -ErrorAction SilentlyContinue
$legacyDir = Join-Path $env:LOCALAPPDATA "Programs\FluentFlyoutNative"
if (Test-Path $legacyDir) {
  Remove-Item -LiteralPath $legacyDir -Recurse -Force -ErrorAction SilentlyContinue
  Write-Host "Removed legacy $legacyDir"
}

# Copy the 3 standalone executables
New-Item -ItemType Directory -Force -Path $installDir | Out-Null
foreach ($m in $modules) {
  $src = Join-Path $dist "$($m.Name).exe"
  $dst = Join-Path $installDir "$($m.Name).exe"
  Copy-Item -LiteralPath $src -Destination $dst -Force
  Set-ItemProperty -Path $runKey -Name $m.RunName -Value "`"$dst`""
  Write-Host "Installed & registered $($m.RunName) -> $dst"
}

# Launch all 3 detached via WMI (no console attached)
foreach ($m in $modules) {
  $exe = Join-Path $installDir "$($m.Name).exe"
  $r = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{ CommandLine = "`"$exe`"" }
  Write-Host "Launched $($m.Name).exe (PID=$($r.ProcessId), ReturnValue=$($r.ReturnValue))"
}
