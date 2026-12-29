<#
.SYNOPSIS
  Uninstalls Windhawk cleanly, removes leftover files/registry keys, restarts Explorer,
  enables cplusplushell's own taskbar tweaks (hide Start + Control Center), and applies them.
  Must run as Administrator (will self-elevate via UAC if needed).
#>
$ErrorActionPreference = "Stop"

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
  Write-Host "Solicitando elevacion (UAC) para desinstalar Windhawk..." -ForegroundColor Yellow
  Start-Process powershell.exe -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`"" -Verb RunAs -Wait
  exit $LASTEXITCODE
}

Write-Host "=== 1. Deteniendo y desinstalando Windhawk ===" -ForegroundColor Cyan
Get-Process -Name "*windhawk*" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
if (Get-Service Windhawk -ErrorAction SilentlyContinue) {
  Stop-Service Windhawk -Force -ErrorAction SilentlyContinue
}
$uninst = "C:\Program Files\Windhawk\uninstall.exe"
if (Test-Path $uninst) {
  Start-Process -FilePath $uninst -ArgumentList "/S" -Wait
  Start-Sleep -Seconds 2
}

Write-Host "=== 2. Limpiando restos de Windhawk ===" -ForegroundColor Cyan
if (Get-Service Windhawk -ErrorAction SilentlyContinue) {
  sc.exe delete Windhawk | Out-Null
}
foreach ($p in @("C:\Program Files\Windhawk", "C:\ProgramData\Windhawk", "$env:APPDATA\Windhawk", "$env:LOCALAPPDATA\Windhawk")) {
  if (Test-Path $p) {
    Remove-Item -LiteralPath $p -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host "Removed $p"
  }
}
foreach ($reg in @("HKLM:\SOFTWARE\Windhawk", "HKCU:\SOFTWARE\Windhawk")) {
  if (Test-Path $reg) {
    Remove-Item -Path $reg -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host "Removed $reg"
  }
}

Write-Host "=== 3. Reiniciando Explorer limpio ===" -ForegroundColor Cyan
Stop-Process -Name explorer -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 2
if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) {
  Start-Process explorer.exe
}
Start-Sleep -Seconds 3

Write-Host "=== 4. Habilitando tweaks propios en settings.json ===" -ForegroundColor Cyan
$cfgPath = Join-Path $env:APPDATA "PlasmaAudioPill\settings.json"
if (Test-Path $cfgPath) {
  $json = Get-Content $cfgPath -Raw | ConvertFrom-Json
  $json.tb_hide_start = $true
  $json.tb_hide_control_center = $true
  $outJson = $json | ConvertTo-Json -Depth 5
  [System.IO.File]::WriteAllText($cfgPath, $outJson, (New-Object System.Text.UTF8Encoding($false)))
  Write-Host "Enabled tb_hide_start=true, tb_hide_control_center=true"
}

Write-Host "=== 5. Aplicando taskbar-tweaks.exe --apply ===" -ForegroundColor Cyan
$tweakExe = Join-Path $env:LOCALAPPDATA "Programs\cplusplushell\taskbar-tweaks.exe"
if (Test-Path $tweakExe) {
  $p = Start-Process -FilePath $tweakExe -ArgumentList "--apply" -PassThru -Wait
  Write-Host "taskbar-tweaks.exe exit code: $($p.ExitCode)"
}
$logPath = Join-Path $env:APPDATA "PlasmaAudioPill\tweak.log"
if (Test-Path $logPath) { Write-Host (Get-Content $logPath -Raw) }
Start-Sleep -Seconds 2
