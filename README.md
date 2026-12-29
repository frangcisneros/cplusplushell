# plasma-audio-pill-windows

Suite de **4 módulos independientes en C++20 nativo** para Windows 11 (Direct2D / DirectWrite / WIC / C++/WinRT / WASAPI / WinHTTP / `winsqlite3.dll`). Sin Electron, sin navegadores embebidos, sin runtime de Rust.

> **Versión hermana para Linux / KDE Plasma 6 (Wayland):** [plasma-audio-pill](https://github.com/frangcisneros/plasma-audio-pill)

## Módulos

| Módulo | Ejecutable | Descripción | Atajo / Trigger |
| --- | --- | --- | --- |
| [`spotlight/`](spotlight/main.cpp) | `spotlight.exe` | Lanzador estilo Raycast con apps Start/UWP, **9 carpetas comunes** (`Downloads`, `Documents`, `Desktop`, `GitHub`, `Pictures`, `Videos`, `Music`, `Home`, `AppData`), **búsqueda asíncrona de archivos vía Everything IPC**, calculadora inline, accesos a Settings, acciones de energía y botón **Ejecutar como admin** (`Ctrl+Shift+Enter`). | `Win` (toque solo) |
| [`volume-pill/`](volume-pill/main.cpp) | `volume-pill.exe` | OSD compacto **`block-meter` (Liquid Fill)** que oculta el OSD nativo de Windows, expandible a mezclador por app, brillo DDC/CI (`dxva2`), selector de salida con detección exacta vía `PKEY_AudioEndpoint_FormFactor` y **conexión/desconexión de auriculares Bluetooth**. Incluye **OSD de cambio de audio (`F8` / SoundSwitch)** (`Headphones` / `Speakers` / `Bluetooth`) y **Caps / Num / Scroll Lock**. | Teclas de volumen / `Ctrl+Alt+V` / `F8` / Lock Keys |
| [`media-pill/`](media-pill/main.cpp) | `media-pill.exe` | Widget en la barra de tareas con ancho estable (cero parpadeo/salto), **letras sincronizadas `.lrc` (LRCLIB)** a la izquierda de la portada en hasta 2 renglones, crossfade de portada con hash anti-portada-vieja, **FFT real WASAPI de 10 bandas** (rebind automático al cambiar de salida + downmix 7.1 + dB por banda), **GSMTC por eventos** y visor **`cover-bleed`** que solo se abre al hacer clic (arriba de la pill). | Clic en la pill / `Ctrl+Alt+M` |
| [`cuotas-ia/`](cuotas-ia/main.cpp) | `cuotas-ia.exe` | 2 íconos de anillo en bandeja del sistema para **OpenCode Go** y **Antigravity** (incluyendo Gemini y Claude/GPT). Gráfico de historial (`history.db` vía `winsqlite3.dll`), previsión de consumo con marca vertical de ritmo (`gone`) y alertas únicas (`turn()` ≥ 90 % o renovado). | Hover / clic en la bandeja |

Todos comparten [`common/d2d.hpp`](common/d2d.hpp): motor Direct2D/DirectWrite/WIC, resortes armónicos (`fursonek/smooth`), superficie `obsidian-flat` con esquinas nativas `win11-8` (`8 px`), y **color de acento compartido desde la última carátula** (`%APPDATA%\PlasmaAudioPill\accent.txt`).

## Capturas

| Widget en barra de tareas (letras + portada + FFT) | Visor `cover-bleed` |
| --- | --- |
| ![Media taskbar](docs/screenshots/media-taskbar.png) | ![Media popup](docs/screenshots/media-popup.png) |

| Volumen `block-meter` (`248×48`) | Mezclador + brillo + salidas |
| --- | --- |
| ![Volume collapsed](docs/screenshots/volume-collapsed.png) | ![Volume expanded](docs/screenshots/volume-expanded.png) |

| OSD (Caps Lock / `F8`) | Cuotas IA (`editorial-clean`) |
| --- | --- |
| ![OSD](docs/screenshots/osd.png) | ![Cuotas IA](docs/screenshots/cuotas-ia.png) |

| Spotlight (carpetas + Everything + admin) |
| --- |
| ![Spotlight](docs/screenshots/spotlight.png) |

## Estructura

```text
plasma-audio-pill-windows/
├── common/d2d.hpp              # Motor Direct2D/DirectWrite/WIC, resortes, DWM y acento compartido
├── spotlight/main.cpp          # spotlight.exe
├── volume-pill/main.cpp        # volume-pill.exe + OSD (F8 / Lock Keys)
├── media-pill/main.cpp         # media-pill.exe (taskbar + popup + FFT + LRCLIB)
├── cuotas-ia/main.cpp          # cuotas-ia.exe (tray rings + historial SQLite + previsión)
├── docs/
│   ├── DESIGN_DECISIONS.md     # Decisiones explícitas e invariantes de diseño
│   ├── STATE_MACHINE.md        # Máquinas de estado (Mermaid) de los 4 módulos
│   ├── style-picker.html       # Selector interactivo de estilos (exporta JSON)
│   └── screenshots/
├── scripts/
│   ├── install.ps1             # Instala los 4 exes, limpia legacy, registra autostart y lanza
│   ├── uninstall.ps1           # Cierra procesos, quita autostart y elimina binarios
│   └── verify-e2e.ps1          # Suite E2E (-FullTransitions para probar toda la matriz)
├── dist/                       # Binarios compilados (4 exes)
└── build.ps1                   # Compila los 4 módulos con MSVC (VS 2022 Build Tools)
```

## Compilar, instalar y verificar

```powershell
# Compilar los 4 módulos
.\build.ps1

# Instalar en %LOCALAPPDATA%\Programs\PlasmaAudioPill, activar autostart y lanzar
.\scripts\install.ps1

# Correr suite E2E completa (procesos, estabilidad sin jitter, transiciones y capturas)
.\scripts\verify-e2e.ps1 -FullTransitions
```

Para desinstalar (preserva configuración e historial de `cuotas-ia`):

```powershell
.\scripts\uninstall.ps1
```

## Documentación técnica

- [Decisiones de diseño e invariantes](docs/DESIGN_DECISIONS.md)
- [Máquinas de estado de todos los módulos](docs/STATE_MACHINE.md)

## Licencia

GPL-3.0-or-later.
