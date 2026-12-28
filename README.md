# plasma-audio-pill-windows

Suite de **3 módulos independientes en C++20 nativo** para Windows 11 (Direct2D / DirectWrite / WIC / C++/WinRT / WASAPI / DWM Acrylic).

> **Importante:** Por ahora los tres módulos conviven en este mismo repositorio, pero son **3 ejecutables separados e independientes** que pueden compilarse, instalarse, ejecutarse o cerrarse por separado (reemplazan al antiguo binario monolítico en Rust).

> **Versión hermana para Linux / KDE Plasma 6 (Wayland):** [plasma-audio-pill](https://github.com/frangcisneros/plasma-audio-pill)

## Módulos

| Módulo | Ejecutable | Descripción | Atajo principal |
| --- | --- | --- | --- |
| [`spotlight/`](spotlight/main.cpp) | `spotlight.exe` | Lanzador de apps estilo Raycast con búsqueda estricta (sin fuzzy disperso), calculadora inline, acciones de energía (EN/ES), accesos directos a Configuración de Windows, botón de escudo **Ejecutar como admin** (`Ctrl+Shift+Enter` o clic derecho) y animaciones por resortes. | `Win` (toque solo) |
| [`volume-pill/`](volume-pill/main.cpp) | `volume-pill.exe` | OSD compacto de volumen (`240×48`) que oculta el OSD nativo de Windows, expandible a mezclador por app (CoreAudio + íconos) y brillo de monitores (`dxva2`) con soporte para nombres personalizados (`monitor_names` en `%APPDATA%\FluentFlyout\settings-native.json`). | Teclas de volumen / `Ctrl+Alt+V` |
| [`media-pill/`](media-pill/main.cpp) | `media-pill.exe` | Widget de música en la barra de tareas con ancho dinámico, portada real GSMTC, **visualizador FFT real de 10 bandas** (WASAPI loopback) coloreado con el tono dominante de la portada y popup con seekbar arrastrable y controles multimedia. | Teclas multimedia / `Ctrl+Alt+M` / clic en la barra |

Todos comparten únicamente el header [`common/d2d.hpp`](common/d2d.hpp) (motor Direct2D/DirectWrite/WIC, resortes armónicos, tema/acento de Windows, acrílico DWM, extracción de color dominante de portada y tokens del sistema de diseño `ui::ds`).

## Capturas

| Widget en barra de tareas (FFT + color de portada) | Popup multimedia |
| --- | --- |
| ![Media taskbar](docs/screenshots/media-taskbar.png) | ![Media popup](docs/screenshots/media-popup.png) |

| Volumen compacto (`240×48`) | Mezclador + brillo (`Valkyrie` / `Samsung`) |
| --- | --- |
| ![Volume collapsed](docs/screenshots/volume-collapsed.png) | ![Volume expanded](docs/screenshots/volume-expanded.png) |

| Spotlight (con botón Admin) |
| --- |
| ![Spotlight](docs/screenshots/spotlight.png) |

## Estructura del repositorio

```text
plasma-audio-pill-windows/
├── common/
│   └── d2d.hpp           # Motor Direct2D/DirectWrite/WIC, DWM y tokens ui::ds
├── spotlight/
│   └── main.cpp          # Módulo 1: spotlight.exe
├── volume-pill/
│   └── main.cpp          # Módulo 2: volume-pill.exe
├── media-pill/
│   └── main.cpp          # Módulo 3: media-pill.exe
├── scripts/
│   ├── install.ps1       # Instala los 3 exes, activa inicio automático y los lanza
│   └── uninstall.ps1     # Cierra los procesos, quita inicio automático y elimina binarios
├── docs/screenshots/
├── dist/                 # Binarios compilados (spotlight, volume-pill, media-pill)
└── build.ps1             # Compila los 3 módulos con MSVC (VS 2022 Build Tools)
```

## Compilar

Requiere **Visual Studio 2022 Build Tools** con el workload de C++ (`cl.exe`, Windows SDK):

```powershell
.\build.ps1
```

Esto genera `dist\spotlight.exe`, `dist\volume-pill.exe` y `dist\media-pill.exe`.

## Instalar y activar inicio automático

Copia los 3 ejecutables a `%LOCALAPPDATA%\Programs\PlasmaAudioPill`, registra cada uno por separado en `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` (`PlasmaSpotlight`, `PlasmaVolumePill`, `PlasmaMediaPill`) y los inicia en segundo plano sin consola:

```powershell
.\scripts\install.ps1
```

Para desinstalar:

```powershell
.\scripts\uninstall.ps1
```

## Licencia

GPL-3.0-or-later.
