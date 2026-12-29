$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force $dist | Out-Null
$vcvars = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
$bat = Join-Path $dist "_build.bat"
@"
@echo off
call "$vcvars" >nul
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /c /I"$root\common" "$root\app\main.cpp" /Fo:"$dist\app.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /c /I"$root\common" "$root\spotlight\main.cpp" /Fo:"$dist\spotlight.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /c /I"$root\common" "$root\volume-pill\main.cpp" /Fo:"$dist\volume-pill.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /c /I"$root\common" "$root\media-pill\main.cpp" /Fo:"$dist\media-pill.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /c /I"$root\common" "$root\cuotas-ia\main.cpp" /Fo:"$dist\cuotas-ia.obj" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /c /I"$root\common" "$root\settings\main.cpp" /Fo:"$dist\settings.obj" || exit /b 1
link /nologo /SUBSYSTEM:WINDOWS /OUT:"$dist\cplusplushell.exe" "$dist\app.obj" "$dist\spotlight.obj" "$dist\volume-pill.obj" "$dist\media-pill.obj" "$dist\cuotas-ia.obj" "$dist\settings.obj" user32.lib gdi32.lib dwmapi.lib shell32.lib ole32.lib uuid.lib advapi32.lib winmm.lib powrprof.lib dxva2.lib winhttp.lib d2d1.lib dwrite.lib windowscodecs.lib windowsapp.lib || exit /b 1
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
Get-ChildItem "$dist\*" | Where-Object { $_.Extension -in ".exe", ".dll" } | Select-Object Name, Length