param(
  [string]$Version = "1.0.0",
  [switch]$Installer
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force $dist | Out-Null

# Locate vcvars64.bat automatically via vswhere (works on local Build Tools & GitHub Actions windows-latest)
$vcvars = $null
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
  $inst = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
  if ($inst) {
    $cand = Join-Path $inst "VC\Auxiliary\Build\vcvars64.bat"
    if (Test-Path $cand) { $vcvars = $cand }
  }
}
if (-not $vcvars) {
  foreach ($p in @(
    "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
    "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
  )) {
    if (Test-Path $p) { $vcvars = $p; break }
  }
}
if (-not $vcvars) { throw "Could not find Visual Studio vcvars64.bat" }

$verClean = $Version.TrimStart('v')
$bat = Join-Path $dist "_build.bat"
@"
@echo off
call "$vcvars" >nul
set VER_DEF=/DCPH_VERSION=\"$verClean\"
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 %VER_DEF% /c /I"$root\common" "$root\app\main.cpp" /Fo:"$dist\app.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 %VER_DEF% /c /I"$root\common" "$root\spotlight\main.cpp" /Fo:"$dist\spotlight.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 %VER_DEF% /c /I"$root\common" "$root\volume-pill\main.cpp" /Fo:"$dist\volume-pill.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 %VER_DEF% /c /I"$root\common" "$root\media-pill\main.cpp" /Fo:"$dist\media-pill.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 %VER_DEF% /c /I"$root\common" "$root\cuotas-ia\main.cpp" /Fo:"$dist\cuotas-ia.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 %VER_DEF% /c /I"$root\common" "$root\settings\main.cpp" /Fo:"$dist\settings.obj" || exit /b 1
link /nologo /SUBSYSTEM:WINDOWS /OUT:"$dist\cplusplushell.exe" "$dist\app.obj" "$dist\spotlight.obj" "$dist\volume-pill.obj" "$dist\media-pill.obj" "$dist\cuotas-ia.obj" "$dist\settings.obj" user32.lib gdi32.lib dwmapi.lib shell32.lib ole32.lib uuid.lib advapi32.lib winmm.lib powrprof.lib dxva2.lib winhttp.lib bcrypt.lib d2d1.lib dwrite.lib windowscodecs.lib windowsapp.lib || exit /b 1
del /q "$dist\*.obj" 2>nul
if exist "$root\taskbar-tweaks\taskbar-tap.cpp" (
  cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /LD "$root\taskbar-tweaks\taskbar-tap.cpp" /Fe:"$dist\taskbar-tap.dll" /Fo:"$dist\taskbar-tap.obj" /link /DEF:"$root\taskbar-tweaks\taskbar-tap.def" ole32.lib oleaut32.lib user32.lib advapi32.lib windowsapp.lib || exit /b 1
  cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /I"$root\common" "$root\taskbar-tweaks\main.cpp" /Fe:"$dist\taskbar-tweaks.exe" /Fo:"$dist\taskbar-tweaks.obj" /link /SUBSYSTEM:WINDOWS user32.lib ole32.lib advapi32.lib || exit /b 1
  del /q "$dist\*.obj" "$dist\*.exp" "$dist\*.lib" 2>nul
)
"@ | Set-Content -Path $bat -Encoding ASCII
cmd /c "`"$bat`""
$code = $LASTEXITCODE
Remove-Item $bat -ErrorAction SilentlyContinue
if ($code -ne 0) { throw "Build failed with exit code $code" }

if ($Installer) {
  $iscc = Get-Command iscc -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -ErrorAction SilentlyContinue
  if (-not $iscc) {
    foreach ($p in @(
      "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
      "C:\Program Files\Inno Setup 6\ISCC.exe"
    )) { if (Test-Path $p) { $iscc = $p; break } }
  }
  if (-not $iscc) { throw "Inno Setup 6 (ISCC.exe) not found. Install Inno Setup 6 or build via GitHub Actions." }
  & $iscc "/DMyAppVersion=$verClean" (Join-Path $root "installer\cplusplushell.iss")
  if ($LASTEXITCODE -ne 0) { throw "Installer build failed with exit code $LASTEXITCODE" }
}

Get-ChildItem "$dist\*" | Where-Object { $_.Extension -in ".exe", ".dll" } | Select-Object Name, Length
