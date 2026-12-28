$ErrorActionPreference = "Stop"
$installDir = Join-Path $env:LOCALAPPDATA "Programs\PlasmaAudioPill"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"

Stop-Process -Name spotlight,volume-pill,media-pill -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

foreach ($name in @("PlasmaSpotlight", "PlasmaVolumePill", "PlasmaMediaPill")) {
  Remove-ItemProperty -Path $runKey -Name $name -ErrorAction SilentlyContinue
}

if (Test-Path $installDir) {
  Remove-Item -LiteralPath $installDir -Recurse -Force
  Write-Host "Removed $installDir"
}
Write-Host "Uninstalled all 3 modules (settings in %APPDATA%\FluentFlyout were preserved)."
