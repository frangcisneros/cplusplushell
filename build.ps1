$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force $dist | Out-Null
$vcvars = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
$bat = Join-Path $dist "_build.bat"
@"
@echo off
call "$vcvars" >nul
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /I"$root\common" "$root\spotlight\main.cpp" /Fe:"$dist\spotlight.exe" /Fo:"$dist\spotlight.obj" /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib dwmapi.lib shell32.lib ole32.lib uuid.lib advapi32.lib winmm.lib powrprof.lib d2d1.lib dwrite.lib windowscodecs.lib || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /I"$root\common" "$root\volume-pill\main.cpp" /Fe:"$dist\volume-pill.exe" /Fo:"$dist\volume-pill.obj" /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib dwmapi.lib shell32.lib ole32.lib uuid.lib advapi32.lib winmm.lib dxva2.lib d2d1.lib dwrite.lib windowscodecs.lib || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /I"$root\common" "$root\media-pill\main.cpp" /Fe:"$dist\media-pill.exe" /Fo:"$dist\media-pill.obj" /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib dwmapi.lib shell32.lib ole32.lib uuid.lib advapi32.lib winmm.lib winhttp.lib d2d1.lib dwrite.lib windowscodecs.lib windowsapp.lib || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W3 /utf-8 /I"$root\common" "$root\cuotas-ia\main.cpp" /Fe:"$dist\cuotas-ia.exe" /Fo:"$dist\cuotas-ia.obj" /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib dwmapi.lib shell32.lib ole32.lib uuid.lib advapi32.lib winmm.lib winhttp.lib d2d1.lib dwrite.lib windowscodecs.lib || exit /b 1
del /q "$dist\*.obj" 2>nul
"@ | Set-Content -Path $bat -Encoding ASCII
cmd /c "`"$bat`""
$code = $LASTEXITCODE
Remove-Item $bat -ErrorAction SilentlyContinue
if ($code -ne 0) { throw "Build failed with exit code $code" }
Get-ChildItem "$dist\*.exe" | Select-Object Name, Length
