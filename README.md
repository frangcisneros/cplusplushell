<div align="center">

# cplusplushell

**Suite de utilidades de escritorio nativa en C++20 para Windows 11.**  
Un único ejecutable (~800 KB · ~63 MB RAM · 0 Electron · 0 WebView) dibujado directo en Direct2D.

[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white)](build.ps1)
[![Windows 11](https://img.shields.io/badge/Windows-11%20x64-0078D4?style=flat-square&logo=windows11&logoColor=white)](https://github.com/frangcisneros/cplusplushell)
[![Direct2D](https://img.shields.io/badge/Render-Direct2D%20%2F%20DWrite-141519?style=flat-square)](common/d2d.hpp)
[![E2E](https://img.shields.io/badge/E2E-39%2F39%20passing-22c55e?style=flat-square)](scripts/verify-e2e.ps1)
[![GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue?style=flat-square)](LICENSE)

<br/>

<img src="docs/media/media-pill.webp" alt="Media Pill en la barra de tareas con letras sincronizadas, onda FFT y visor cover-bleed" width="760" />

</div>

---

Cada módulo corre en su propio hilo de UI dentro de **`cplusplushell.exe`** con animaciones a la tasa de refresco nativa del monitor, superficie `obsidian-flat` con esquinas `win11-8` y **acento dinámico compartido** extraído de la portada que esté sonando (con ajuste de contraste HSL para tema oscuro y claro).

> Versión hermana para Linux / KDE Plasma 6 (Wayland): **[plasma-audio-pill](https://github.com/frangcisneros/plasma-audio-pill)**

---

### Media Pill

- **Widget en la barra de tareas** de ancho estable (cero salto ni parpadeo), título sin truncar y **visualizador FFT WASAPI de 10 bandas** con rebind automático al cambiar de salida y downmix 7.1.
- **Letras sincronizadas `.lrc` (LRCLIB)** a la izquierda de la portada en hasta 2 renglones, con adelanto configurable (`+350 ms` por defecto) y limpieza automática de sufijos `- Live` / `Remaster`.
- **Visor `cover-bleed`** que se abre solo al hacer clic en la pill (o `Ctrl+Alt+M`), con búsqueda en línea de tiempo, cambio de sesión GSMTC y crossfade de portada anti-caché.

---

### Volumen & OSD

<p align="center">
  <img src="docs/media/volume.webp" alt="Control de volumen Liquid Fill, OSD de cambio de salida y mezclador expandible" width="760" />
</p>

- **Barra `block-meter` (Liquid Fill)** que reemplaza y oculta el OSD nativo de Windows.
- **Panel expandible** con mezclador por app, brillo DDC/CI (`dxva2`), selector de salida con detección vía `PKEY_AudioEndpoint_FormFactor` y conexión/desconexión de auriculares Bluetooth.
- **Avisos OSD** minimalistas al cambiar el dispositivo de salida de audio (`Headphones` / `Speakers` / `Bluetooth`) y con teclas de bloqueo (`Caps` / `Num` / `Scroll Lock`).

---

### Spotlight

<p align="center">
  <img src="docs/media/spotlight.webp" alt="Lanzador Spotlight con búsqueda Everything y calculadora inline" width="760" />
</p>

- Se abre con un toque en **`Win`**, con animaciones críticamente amortiguadas (`omega = 26, zeta = 1.0`).
- Indexa apps Win32/UWP, **9 carpetas rápidas** (`Downloads`, `Documents`, `Desktop`, `GitHub`, `Pictures`, `Videos`, `Music`, `Home`, `AppData`), **búsqueda asíncrona de archivos vía Everything IPC**, accesos de Settings, acciones de energía, **calculadora inline** y ejecución como administrador (`Ctrl+Shift+Enter`).

---

### Cuotas IA

<p align="center">
  <img src="docs/media/cuotas-ia.webp" alt="Cuotas IA en bandeja del sistema con gráfico de historial y previsión" width="760" />
</p>

- **2 íconos de anillo** (o porcentaje numérico) en la bandeja para **OpenCode Go** (`5 h`, `semanal`, `mensual`) y **Antigravity** (`Gemini` y `Claude & GPT`).
- Gráfico de consumo e historial persistido en SQLite (`winsqlite3.dll` del sistema), proyección de agotamiento, marca vertical de ritmo transcurrido (`gone`) y alertas únicas al cruzar el umbral o renovar.

---

### Settings en vivo

<p align="center">
  <img src="docs/media/settings.webp" alt="Menú nativo de configuración con secciones y buscador en vivo" width="760" />
</p>

- Interfaz nativa con **6 secciones y buscador instantáneo** para personalizar cada detalle: material (`Obsidian`, `Glass`, `Liquid`, `Frost`), esquinas, tema, acento, estilos de volumen/media, ancho y adelanto de letras, carpetas de Spotlight, alertas de Cuotas IA y tweaks de taskbar.
- Guarda en `%APPDATA%\PlasmaAudioPill\settings.json` y aplica los cambios **al instante sin reiniciar**. Se abre desde Spotlight (`settings`), clic derecho en Cuotas IA o `cplusplushell.exe --settings`.

---

## Instalación rápida

Requisitos: **Windows 11 x64** y **Visual Studio 2022 Build Tools** (C++).

```powershell
# Compilar cplusplushell.exe y el helper opcional taskbar-tweaks
.\build.ps1

# Instalar en %LOCALAPPDATA%\Programs\cplusplushell, activar autostart y lanzar
.\scripts\install.ps1

# Verificar toda la suite (estabilidad, transiciones y Settings)
.\scripts\verify-e2e.ps1 -FullTransitions
```

### Atajos y CLI

| Comando / Atajo | Acción |
| --- | --- |
| `Win` (toque solo) · `--toggle-spotlight` | Abrir / cerrar Spotlight |
| Teclas de volumen · `Ctrl+Alt+V` · `--toggle-volume` | Mostrar / expandir Volumen |
| Clic en Media Pill · `Ctrl+Alt+M` · `--toggle-media` | Abrir / cerrar visor de Media |
| Spotlight → `settings` · `--settings` | Abrir ventana de Settings |
| `cplusplushell.exe --quit` | Cerrar todos los módulos limpiamente |

### Taskbar Tweaks (alternativa opcional a Windhawk)

Incluye [`taskbar-tweaks/`](taskbar-tweaks/) (`taskbar-tweaks.exe` + `taskbar-tap.dll`), un helper basado en `InitializeXamlDiagnosticsEx` + `IVisualTreeService3` (sin MinHook ni descarga de PDBs) para ocultar el **botón Inicio** y el **Centro de Control**.

- Se activa desde **Settings → Taskbar (Tweak)** o migrando desde Windhawk con `.\scripts\replace-windhawk.ps1`.
- Reversible en cualquier momento con `taskbar-tweaks.exe --revert`.

### Desinstalar

```powershell
.\scripts\uninstall.ps1
```
*(Conserva `settings.json` y el historial de Cuotas IA.)*

---

## Estructura y documentación

```text
cplusplushell/
├── app/main.cpp             # Entrada unificada, supervisor IPC y CLI
├── common/                  # d2d.hpp (motor Direct2D/resortes/contraste), settings.hpp, modules.hpp
├── media-pill/main.cpp      # Taskbar widget, visor cover-bleed, FFT WASAPI y LRCLIB
├── volume-pill/main.cpp     # Volumen, mixer, brillo DDC/CI, Bluetooth y OSD
├── spotlight/main.cpp       # Lanzador Win, carpetas rápidas y Everything IPC
├── cuotas-ia/main.cpp       # Bandeja OpenCode Go + Antigravity e historial SQLite
├── settings/main.cpp        # Panel nativo buscable de configuración en vivo
├── taskbar-tweaks/          # Helper opcional XAML Diagnostics (Start + Control Center)
├── docs/                    # DESIGN_DECISIONS.md, STATE_MACHINE.md y demos .webp
└── scripts/                 # install.ps1, uninstall.ps1, verify-e2e.ps1, replace-windhawk.ps1
```

- [Decisiones de diseño e invariantes](docs/DESIGN_DECISIONS.md)
- [Máquinas de estado](docs/STATE_MACHINE.md)

## Licencia

[GPL-3.0-or-later](LICENSE).
