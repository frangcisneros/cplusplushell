$ErrorActionPreference = "Stop"
$installDir = Join-Path $env:LOCALAPPDATA "Programs\cplusplushell"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"

Stop-Process -Name cplusplushell,spotlight,volume-pill,media-pill,cuotas-ia,settings -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300

foreach ($name in @("cplusplushell", "PlasmaSpotlight", "PlasmaVolumePill", "PlasmaMediaPill", "PlasmaCuotasIa")) {
  Remove-ItemProperty -Path $runKey -Name $name -ErrorAction SilentlyContinue
}

if (Test-Path $installDir) {
  Remove-Item -LiteralPath $installDir -Recurse -Force
  Write-Host "Removed $installDir"
}
Write-Host "Uninstalled cplusplushell (settings and cuotas-ia history were preserved)."
