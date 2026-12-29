<div align="center">

# `cplusplushell`

**Una sola suite nativa en C++20 para Windows 11.**  
Lanzador · Volumen & OSD · Media con letras sincronizadas · Cuotas IA · Ajustes en vivo.

**~800 KB** · **~63 MB RAM** · **0 Electron** · **0 navegadores** · **1 solo proceso**

[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white)](build.ps1)
[![Windows 11](https://img.shields.io/badge/Windows-11%20x64-0078D4?style=flat-square&logo=windows11&logoColor=white)](https://github.com/frangcisneros/cplusplushell)
[![Direct2D](https://img.shields.io/badge/Render-Direct2D%20%2F%20DWrite-141519?style=flat-square)](common/d2d.hpp)
[![E2E](https://img.shields.io/badge/E2E-39%2F39%20passing-22c55e?style=flat-square)](scripts/verify-e2e.ps1)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue?style=flat-square)](LICENSE)

<br/>

<img src="docs/media/media-demo.webp" alt="Media pill en la barra de tareas con letras sincronizadas, onda FFT y visor cover-bleed" width="540" />

</div>

---

## Por qué existe

Windows 11 tiene un diseño bonito, pero sus utilidades cotidianas suelen sentirse lentas, rígidas o repartidas en apps pesadas basadas en Electron. **`cplusplushell`** reemplaza y mejora todo eso en **un único binario nativo `cplusplushell.exe`** renderizado directamente con **Direct2D + DirectWrite + WIC + C++/WinRT + WASAPI** a la tasa de refresco nativa de tu monitor.

> **Versión hermana para Linux / KDE Plasma 6 (Wayland):** [plasma-audio-pill](https://github.com/frangcisneros/plasma-audio-pill)

---

## Demos en vivo

| Volumen `block-meter` + mezclador | Spotlight + Everything + calc |
| :---: | :---: |
| <img src="docs/media/volume-demo.webp" alt="Demo de control de volumen" width="268" /> | <img src="docs/media/spotlight-demo.webp" alt="Demo de Spotlight" width="460" /> |

| Ajustes personalizables en vivo (`settings`) | Widget en la barra de tareas |
| :---: | :---: |
| <img src="docs/media/settings-demo.webp" alt="Demo de Settings" width="460" /> | ![Media taskbar](docs/screenshots/media-taskbar.png) |

---

## Qué incluye (1 solo ejecutable, 5 módulos en hilos aislados)

Cada módulo corre en su propio hilo de UI con su propia cola de mensajes y `ID2D1Factory`, así ninguno puede bloquear a los demás:

| Módulo | Función | Atajo / Trigger |
| --- | --- | --- |
| **Media Pill** | Widget de ancho estable en la barra de tareas (cero salto/parpadeo), **letras sincronizadas `.lrc` (LRCLIB)** a la izquierda de la portada en hasta 2 renglones con **adelanto configurable (+350 ms por defecto)**, crossfade de portada con hash anti-portada-vieja, **FFT real WASAPI de 10 bandas** (rebind automático, downmix 7.1, dB por banda), **GSMTC por eventos** y visor **`cover-bleed`** que solo se abre al hacer clic. | Clic en pill / `Ctrl+Alt+M` |
| **Volume Pill & OSD** | Barra **`block-meter` (Liquid Fill)** recortada con precisión pixel-perfect que oculta el OSD nativo de Windows. Expandible a mezclador por app, brillo DDC/CI (`dxva2`), selector de salida con detección exacta vía `PKEY_AudioEndpoint_FormFactor` y **conexión/desconexión de auriculares Bluetooth**. Incluye **OSD corto (`Headphones` / `Speakers`)** al cambiar salida (`F8` / SoundSwitch) y **Caps / Num / Scroll Lock**. | Volumen / `Ctrl+Alt+V` / `F8` / Lock Keys |
| **Spotlight** | Lanzador estilo Raycast con apps Start/UWP, **9 carpetas rápidas** (`Downloads`, `Documents`, `Desktop`, `GitHub`, `Pictures`, `Videos`, `Music`, `Home`, `AppData`), **búsqueda asíncrona Everything IPC**, calculadora inline, accesos a Settings, acciones de energía y botón **Ejecutar como admin** (`Ctrl+Shift+Enter`). | `Win` (toque solo) |
| **Cuotas IA** | 2 íconos de anillo (o porcentaje numérico) en bandeja para **OpenCode Go** y **Antigravity** (Gemini + Claude & GPT). Gráfico de historial (`history.db` vía `winsqlite3.dll`), previsión de consumo con marca vertical de ritmo (`gone`) y alertas únicas (`turn()`). | Hover / clic en bandeja |
| **Settings** | Menú nativo con **secciones laterales, buscador instantáneo, toggles, pickers segmentados, sliders y presets de color**. Todos los cambios se guardan en `%APPDATA%\PlasmaAudioPill\settings.json` y se aplican **en vivo sin reiniciar** (`PlasmaSettingsChanged`). | Spotlight → `settings` · Bandeja → clic derecho · `cplusplushell.exe --settings` |

Además, todos los módulos comparten [`common/d2d.hpp`](common/d2d.hpp): curvas y resortes suaves inspirados en [`fursonek/smooth`](https://github.com/fursonek/smooth), superficie `obsidian-flat` (o `smooth-glass` / `liquid-glass` / `acrylic-frost`), esquinas nativas `win11-8` (`8 px`, sin doble borde) y **color de acento extraído y persistido desde la última carátula** (`%APPDATA%\PlasmaAudioPill\accent.txt`).

---

## Capturas

| Ajustes en vivo (`cplusplushell Settings`) | Cuotas IA (`editorial-clean`) |
| --- | --- |
| ![Settings](docs/screenshots/settings.png) | ![Cuotas IA](docs/screenshots/cuotas-ia.png) |

| Visor `cover-bleed` | Mezclador + brillo + salidas |
| --- | --- |
| ![Media popup](docs/screenshots/media-popup.png) | ![Volume expanded](docs/screenshots/volume-expanded.png) |

| Spotlight (`down` → Carpetas + Everything) | Volumen `block-meter` | OSD (`Caps Lock` / `F8`) |
| --- | --- | --- |
| ![Spotlight](docs/screenshots/spotlight.png) | ![Volume collapsed](docs/screenshots/volume-collapsed.png) | ![OSD](docs/screenshots/osd.png) |

---

## Alternativa opcional a Windhawk (`taskbar-tweaks`)

El repositorio incluye un helper **opcional** ([`taskbar-tweaks/`](taskbar-tweaks/)) que replica los dos tweaks más comunes de Windows 11 sin MinHook ni descarga de símbolos PDB:

- **Ocultar botón Inicio** (`Taskbar.ExperienceToggleButton` / `AutomationId="StartButton"` → `Visibility=Collapsed`)
- **Ocultar Centro de Control** (`SystemTray.OmniButton#ControlCenterButton` → `MaxWidth=0`, `Opacity=0`, `IsHitTestVisible=false`)

Usa directamente la API nativa `InitializeXamlDiagnosticsEx` + `IVisualTreeService3` de `Windows.UI.Xaml.dll` con un TAP COM ligero (`taskbar-tap.dll`).

> **Nota:** Windows permite un único consumidor de XAML Diagnostics por proceso `explorer.exe`. Si ya usás Windhawk (`windows-11-taskbar-styler`), dejá los toggles apagados en **Settings → Taskbar (Tweak)** o desactivá Windhawk antes de probar `--apply`. Podés revertir en cualquier momento con `taskbar-tweaks.exe --revert`.

---

## Arquitectura

```text
cplusplushell/
├── app/main.cpp                  # Punto de entrada unificado + supervisor IPC + CLI flags
├── common/
│   ├── d2d.hpp                   # Motor Direct2D/DirectWrite/WIC, resortes, DWM y acento compartido
│   ├── settings.hpp              # Configuración JSON hot-reload (%APPDATA%\PlasmaAudioPill\settings.json)
│   └── modules.hpp               # Interfaces entre supervisor y módulos
├── spotlight/main.cpp            # Lanzador Win + carpetas + Everything IPC asíncrono
├── volume-pill/main.cpp          # Volumen + mixer + brillo DDC/CI + BT + OSD (F8 / Lock Keys)
├── media-pill/main.cpp           # Taskbar widget + visor cover-bleed + FFT WASAPI + LRCLIB
├── cuotas-ia/main.cpp            # Tray rings/percent + SQLite (winsqlite3.dll) + previsión
├── settings/main.cpp             # UI nativa buscable de personalización en vivo
├── taskbar-tweaks/               # Helper opcional XAML Diagnostics (taskbar-tweaks.exe + taskbar-tap.dll)
├── docs/
│   ├── DESIGN_DECISIONS.md       # Decisiones de diseño e invariantes del proyecto
│   ├── STATE_MACHINE.md          # Máquinas de estado (Mermaid) de todos los módulos
│   ├── style-picker.html         # Selector HTML interactivo de estilos
│   ├── media/                    # Clips animados .webp grabados con ffmpeg
│   └── screenshots/              # Capturas frescas generadas por verify-e2e.ps1
├── scripts/
│   ├── install.ps1               # Instala en %LOCALAPPDATA%\Programs\cplusplushell, autostart y lanza
│   ├── uninstall.ps1             # Cierra proceso, quita autostart y elimina binarios
│   └── verify-e2e.ps1            # Suite E2E completa (-FullTransitions)
└── build.ps1                     # Compila todo con MSVC (VS 2022 Build Tools)
```

---

## Compilar, instalar y usar

```powershell
# Compilar cplusplushell.exe + taskbar-tweaks
.\build.ps1

# Instalar en %LOCALAPPDATA%\Programs\cplusplushell, registrar autostart y lanzar
.\scripts\install.ps1

# Correr suite E2E completa (estabilidad sin jitter, transiciones, Settings y capturas)
.\scripts\verify-e2e.ps1 -FullTransitions
```

### Flags de línea de comandos

```powershell
cplusplushell.exe --settings           # Abre o enfoca la ventana de Settings
cplusplushell.exe --toggle-spotlight   # Abre/cierra Spotlight
cplusplushell.exe --toggle-volume      # Abre/expande el control de volumen
cplusplushell.exe --toggle-media       # Abre/cierra el visor de media
cplusplushell.exe --quit               # Cierra limpiamente todos los módulos
```

### Desinstalar

```powershell
.\scripts\uninstall.ps1
```
*(Preserva `settings.json` y el historial `history.db` de Cuotas IA.)*

---

## Documentación técnica

- [Decisiones de diseño e invariantes](docs/DESIGN_DECISIONS.md)
- [Máquinas de estado de todos los módulos](docs/STATE_MACHINE.md)

## Licencia

[GPL-3.0-or-later](LICENSE).
