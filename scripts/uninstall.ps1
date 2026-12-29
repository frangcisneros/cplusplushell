$ErrorActionPreference = "Stop"
$installDir = Join-Path $env:LOCALAPPDATA "Programs\PlasmaAudioPill"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"

Stop-Process -Name spotlight,volume-pill,media-pill,cuotas-ia -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

foreach ($name in @("PlasmaSpotlight", "PlasmaVolumePill", "PlasmaMediaPill", "PlasmaCuotasIa")) {
  Remove-ItemProperty -Path $runKey -Name $name -ErrorAction SilentlyContinue
}

if (Test-Path $installDir) {
  Remove-Item -LiteralPath $installDir -Recurse -Force
  Write-Host "Removed $installDir"
}
Write-Host "Uninstalled all 4 modules (settings and cuotas-ia history were preserved)."
